# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""binread.py ADDRESS COUNT [i32|u32|i16|u16|u8|f32|q12]: constants as the local binary (analysis/libGame.so) has them. The
listing hides trailing zero bytes, so read tables from here. q12 prints 32-bit values over 4096. Prints to the terminal:
what it prints stays out of the repository (tables go through scripts/extract_tables.py at setup)."""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parent))
from extract_tables import GameBinary  # noqa: E402
import trace as listing  # noqa: E402

FORMS = {'i32': ('i', 4), 'u32': ('I', 4), 'i16': ('h', 2), 'u16': ('H', 2), 'u8': ('B', 1), 'f32': ('f', 4), 'q12': ('i', 4)}

if __name__ == '__main__':
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    address, count = int(sys.argv[1], 0), int(sys.argv[2], 0)
    form = sys.argv[3] if len(sys.argv) > 3 else 'i32'
    code, size = FORMS[form]
    data = GameBinary((listing.ROOT / 'analysis' / 'libGame.so').read_bytes()).read(address, count * size)
    values = struct.unpack(f'<{count}{code}', data)
    print(' '.join(f'{v / 4096:.3f}' if form == 'q12' else str(v) for v in values))
