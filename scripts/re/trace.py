# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""trace.py SYMBOL...: print the instructions of functions in the local IDA listing (analysis/.i64_cache/
libGame.so.asm, not in the repository), labels kept, blank and comment lines dropped. Symbols are mangled names
as they start a line in the listing, e.g. _ZN4cGPS7ProcessEv."""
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
CACHE = ROOT / 'analysis' / '.i64_cache' / 'asm_index.pkl'


def load():
    if not ASM.exists():
        sys.exit(f'{ASM} not found: the listing is local and not part of the repository')
    lines = ASM.read_text(errors='ignore').splitlines()
    if CACHE.exists() and CACHE.stat().st_mtime > ASM.stat().st_mtime:
        index = pickle.loads(CACHE.read_bytes())
    else:
        index = {}
        for i, line in enumerate(lines):
            m = re.match(r'^([A-Za-z_.$][\w.$]*)\s*(;.*)?$', line)
            if m and not line.startswith(' '):
                index.setdefault(m.group(1), i)
        CACHE.write_bytes(pickle.dumps(index))
    return lines, index


def dump(lines, index, sym):
    i = index.get(sym)
    if i is None:
        return [sym + ' NOT FOUND']
    out = [sym]
    for line in lines[i + 1:]:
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
