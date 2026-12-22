# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""trace.py SYMBOL...: print the instructions of functions in the local IDA listing (analysis/.i64_cache/
libGame.so.asm, not in the repository), labels kept, blank and comment lines dropped. Symbols are mangled names
as they start a line in the listing, e.g. _ZN4cGPS7ProcessEv."""
import mmap
import os
import pickle
import re
import subprocess
import sys
from pathlib import Path

def repo_root():
    """This checkout, or from a git worktree (which has no local analysis/) the main one."""
    here = Path(__file__).resolve().parents[2]
    if (here / 'analysis').exists():
        return here
    common = subprocess.run(['git', 'rev-parse', '--git-common-dir'], cwd=here, text=True, capture_output=True).stdout.strip()
    return (here / common).resolve().parent if common else here


ROOT = repo_root()
ASM = ROOT / 'analysis' / '.i64_cache' / 'libGame.so.asm'
CACHE = ROOT / 'analysis' / '.i64_cache'
LABEL = re.compile(rb'^([A-Za-z_.$][\w.$]*)[ \t]*(?:;.*)?\r?$')
BRANCH = re.compile(rb'^\s+(?:BL|B)\s+\.?(_Z\w+)')
TAKEN = re.compile(rb'^\s+(?:ADRP|ADRL|ADR)\s+\w+, #?(_Z\w+?)(?:_ptr)?(?:@PAGE)?\s*(?:;.*)?\r?$')
SLOT = re.compile(rb'^(?:\S+)?\s+DCQ (_Z\w+)')
QUALIFIED = re.compile(rb'\b([A-Za-z_]\w*)::(~?\w+)\(')


class Listing:
    """The listing, read by byte offset: a lookup touches only the routine asked for, not the 200 MB around it."""

    def __init__(self):
        self.file = ASM.open('rb')
        self.data = mmap.mmap(self.file.fileno(), 0, access=mmap.ACCESS_READ)

    def body(self, offset):
        end = self.data.find(b'; End of function', offset)
        text = self.data[offset:end if end >= 0 else len(self.data)].decode('utf-8', 'ignore')
        return text.splitlines()[1:]


def cached(name, version=2):
    """One of the listing's indexes, built (all of them, about half a minute) when the listing is newer."""
    path = CACHE / f'{name}.v{version}.pkl'
    if not path.exists() or path.stat().st_mtime < ASM.stat().st_mtime:
        build(version)
    return pickle.loads(path.read_bytes())


def build(version):
    """offsets: symbol -> its byte offset. callers: symbol -> {routine that branches to it: how often}. takers: symbol ->
    the routines (or `vtable`-like labels) that take its address. callees: routine -> the symbols it branches to or takes.
    names: every Class::Method the listing spells."""
    offsets, callers, takers, callees, names = {}, {}, {}, {}, set()
    current, at = None, 0
    with ASM.open('rb') as f:
        for line in f:
            first = line[:1]
            if first not in (b' ', b'\t', b'\r', b'\n', b';'):
                m = LABEL.match(line)
                if m:
                    label = m.group(1).decode()
                    offsets.setdefault(label, at)
                    if not label.startswith(('loc_', 'locret_', 'def_')):
                        current = label
                elif b'DCQ' in line:
                    current = line.split()[0].decode('utf-8', 'ignore')
            if b'_Z' in line and current:
                m = BRANCH.match(line)
                if m:
                    target = m.group(1).decode()
                    routine = callers.setdefault(target, {})
                    routine[current] = routine.get(current, 0) + 1
                    callees.setdefault(current, {})[target] = 'call'
                else:
                    m = TAKEN.match(line) or SLOT.match(line)
                    if m:
                        target = m.group(1).decode()
                        takers.setdefault(target, set()).add(current)
                        callees.setdefault(current, {}).setdefault(target, 'address')
            if b'::' in line:
                for m in QUALIFIED.finditer(line):
                    names.add((m.group(1) + b'::' + m.group(2)).decode())
            at += len(line)
    for name, value in dict(offsets=offsets, callers=callers, takers=takers, callees=callees, names=names).items():
        path = CACHE / f'{name}.v{version}.pkl'
        part = path.with_suffix(f'.{os.getpid()}.part')   # (agents share the cache: each file appears whole)
        part.write_bytes(pickle.dumps(value, protocol=pickle.HIGHEST_PROTOCOL))
        os.replace(part, path)


def load():
    if not ASM.exists():
        sys.exit(f'{ASM} not found: the listing is local and not part of the repository')
    return Listing(), cached('offsets')


def dump(lines, index, sym):
    i = index.get(sym)
    if i is None:
        return [sym + ' NOT FOUND']
    out = [sym]
    for line in lines.body(i) if isinstance(lines, Listing) else lines[i + 1:]:
        if '; End of function' in line:
            break
        stripped = line.strip()
        if not stripped or stripped.startswith(';'):
            continue
        m = re.match(r'^(loc_\w+|locret_\w+|def_\w+)', line)
        if m:
            out.append(m.group(1))
            continue
        if line.startswith(' ') and re.match(r'^\s+[A-Z][A-Z0-9.]*(\s|$)', line):
            out.append(stripped)
    return out


if __name__ == '__main__':
    listing, symbols = load()
    for name in sys.argv[1:]:
        print('\n'.join(dump(listing, symbols, name)))
        print()
