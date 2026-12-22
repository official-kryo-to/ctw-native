# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""callers.py SYMBOL [FILTER]: the functions in the local IDA listing whose code branches to SYMBOL (BL / B), with
how often, then the functions and tables that take its address (a callback bound to a script, a vtable slot). FILTER
keeps names containing it."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import trace as listing  # noqa: E402

if __name__ == '__main__':
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    listing.load()
    sym = sys.argv[1]
    flt = sys.argv[2].lower() if len(sys.argv) > 2 else ''
    for name, n in sorted(listing.cached('callers').get(sym, {}).items()):
        if flt in name.lower():
            print(n, name)
    for name in sorted(listing.cached('takers').get(sym, ())):
        if flt in name.lower():
            print('address taken in', name)
