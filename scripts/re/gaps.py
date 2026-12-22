# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""gaps.py PREFIX...: what porting a class or a mission namespace (kena03, cMissionLauncher) still needs. Lists its
routines with their sizes in instructions, then the routines outside it that it calls: first those the port's source
does not name yet, then those it does and where. Start here before reading a family's listing.

  python scripts/re/gaps.py kena03            the report
  python scripts/re/gaps.py --rank kena jaoa  one line per namespace starting so: size, missing calls (easiest first)"""
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import trace as listing  # noqa: E402
from port_check import mangled_name  # noqa: E402

NAMED = re.compile(r'\b([A-Za-z_]\w*)::(~?\w+)')
PLUMBING = re.compile(r'cWeakP|cMemoryManager|cCallBack|D[012]Ev$|__cxa|_Znwm|_ZdlPv|cScriptProcessBase|cScriptSequenceBase'
                      r'|TimerImpl|InitMissionText|EntityC[12]|Array')


def first_part(sym):
    m = re.match(r'_ZT?[VN]?N?K?(\d+)', sym)
    return sym[m.end():m.end() + int(m.group(1))] if m else ''


def port_names():
    """Class::Method -> the first place the port's source names it."""
    root, out = Path(__file__).resolve().parents[2], {}
    for folder in ('port/game', 'port/src'):
        for path in sorted((root / folder).rglob('*.*')):
            if path.suffix not in ('.cpp', '.h'):
                continue
            for n, line in enumerate(path.read_text(encoding='utf-8', errors='ignore').splitlines(), 1):
                for m in NAMED.finditer(line):
                    out.setdefault(f'{m.group(1)}::{m.group(2)}', f'{path.relative_to(root).as_posix()}:{n}')
    return out


def family(prefix, offsets):
    return sorted(s for s in offsets if s.startswith('_ZN') and not s.endswith('_ptr') and first_part(s) == prefix)


def outside(prefix, routines, callees):
    out = {}
    for r in routines:
        for target, how in callees.get(r, {}).items():
            if how == 'call' and first_part(target) != prefix and not PLUMBING.search(target):
                out.setdefault(target, []).append(r)
    return out


if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    lines, offsets = listing.load()
    callees, ported = listing.cached('callees'), port_names()
    size = lambda s: len(listing.dump(lines, offsets, s)) - 1
    if sys.argv[1] == '--rank':
        spaces = {first_part(s) for s in offsets if s.startswith('_ZN')}
        rows = []
        for space in sorted(s for s in spaces if s.startswith(tuple(sys.argv[2:]))):
            routines = family(space, offsets)
            missing = [c for c in outside(space, routines, callees) if mangled_name(c) not in ported]
            rows.append((len(missing), space, sum(map(size, routines)), len(routines)))
        for missing, space, instructions, count in sorted(rows):
            print(f'{space:14} {count:4} routines {instructions:6} instructions {missing:4} calls the port does not name')
        sys.exit()
    for prefix in sys.argv[1:]:
        routines = family(prefix, offsets)
        print(f'== {prefix}: {len(routines)} routines')
        for r in routines:
            print(f'{size(r):6} {r}')
        calls = outside(prefix, routines, callees)
        absent = sorted((c for c in calls if mangled_name(c) not in ported), key=lambda c: (-len(calls[c]), c))
        print(f'\n-- calls the port does not name ({len(absent)})')
        for c in absent:
            print(f'{len(calls[c]):4} {c}')
        print('\n-- calls the port names (check the place: a name may only be a Not ported note)')
        for c in sorted(c for c in calls if mangled_name(c) in ported):
            print(f'{len(calls[c]):4} {c}  {ported[mangled_name(c)]}')
