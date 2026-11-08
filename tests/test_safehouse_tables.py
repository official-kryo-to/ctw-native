# SPDX-License-Identifier: GPL-3.0-only
# Copyright (C) 2026 Kryo.to
# See LICENSE in the repository root.
"""Safehouse extension layout on synthetic reads; no game data is required."""
from pathlib import Path
import struct
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
from extract_tables import GameBinary


class SafehouseTableTests(unittest.TestCase):
    def test_placement_offset_preserves_all_eight_bytes_after_existing_fields(self):
        game = GameBinary.__new__(GameBinary)
        placement = struct.pack('<ii', -1234567, 0)
        reads = []

        def read(address, count):
            reads.append((address, count))
            if address == 0x47de20:
                self.assertEqual(count, 8)
                return placement
            return bytes((address + i) & 255 for i in range(count))

        game.read = read
        table = game.safehouses()
        self.assertEqual(table[:8], b'CTWSH003')
        self.assertEqual(len(table), 2048)
        self.assertEqual(table[2040:], placement)
        self.assertEqual(reads.count((0x47de20, 8)), 1)
        self.assertEqual(table[2024:2032], bytes((0x47ec70 + i) & 255 for i in range(8)))
        self.assertEqual(table[2032:2040], bytes((0x47ca50 + i) & 255 for i in range(8)))


if __name__ == '__main__':
    unittest.main()
