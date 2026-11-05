# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""find.py TEXT...: the listing's function symbols containing every TEXT, with their sizes in instructions, for trace.py.
Example: find.py cPed Melee"""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import trace as listing  # noqa: E402

if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    lines, index = listing.load()
    for name in sorted(index):
        if name.startswith('_Z') and not name.endswith('_ptr') and all(t in name for t in sys.argv[1:]):
            size = len(listing.dump(lines, index, name)) - 1
            if size:
                print(f'{size:6} {name}')
