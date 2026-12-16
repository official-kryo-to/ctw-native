# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""callers.py SYMBOL [FILTER]: the functions in the local IDA listing whose code branches to SYMBOL (BL / B), with
how often; FILTER keeps names containing it. A function only taken by address (a callback, a vtable) shows no
callers: grep the listing for SYMBOL_ptr as well."""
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

if __name__ == '__main__':
    if not ASM.exists():
        sys.exit(f'{ASM} not found: the listing is local and not part of the repository')
    sym = sys.argv[1]
    flt = sys.argv[2].lower() if len(sys.argv) > 2 else ''
    label = re.compile(r'^([A-Za-z_.$][\w.$]*)\s*(;.*)?$')
    branch = re.compile(r'^\s+(BL|B)\s+\.?' + re.escape(sym) + r'(\s|$)')
    current = None
    counts = {}
    with ASM.open(errors='ignore') as f:
        for line in f:
            if line[:1] not in ' \t\n;' and line.strip():
                m = label.match(line)
                if m and m.group(1).startswith('_Z'):
                    current = m.group(1)
                continue
            if current and branch.match(line) and flt in current.lower():
                counts[current] = counts.get(current, 0) + 1
    for name, n in sorted(counts.items()):
        print(n, name)
