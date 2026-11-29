import contextlib
import importlib.util
import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch


class PortCheckTests(unittest.TestCase):
    def test_commit_size_check_preserves_changed_line_inventory(self):
        script = Path(__file__).resolve().parents[1] / 'scripts/re/port_check.py'
        spec = importlib.util.spec_from_file_location('port_check_regression', script)
        checker = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(checker)

        def git(*args):
            if args[0] == 'status':
                return ''
            if args[0] == 'diff':
                return 'tests/test_probe.py\n'
            if args[0] == 'rev-list':
                return '0123456789\n'
            if args[0] == 'show':
                return '1\t0\ttests/test_probe.py\n'
            if args[0] == 'log':
                return 'Ported: test\nNot ported: none\nVerified: synthetic\n'
            raise AssertionError(args)

        previous = Path.cwd()
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for name in ('port/game/ctw_plugin.h', 'ctw-modkit/include/ctw_plugin.h'):
                header = root / name
                header.parent.mkdir(parents=True, exist_ok=True)
                header.write_text('// identical public ABI\n', encoding='utf-8')
            (root / '.port-ledger.txt').write_text('symbol _ZN3Foo3BarEv\n', encoding='utf-8')
            try:
                os.chdir(root)
                with patch.object(checker, 'git', side_effect=git), \
                     patch.object(checker, 'added_lines', return_value={'tests/test_probe.py': {1: 'check(true);'}}), \
                     patch.object(checker.listing, 'load', return_value=([], {})), \
                     patch.object(checker.listing, 'dump', return_value=['_ZN3Foo3BarEv', 'RET']), \
                     contextlib.redirect_stdout(io.StringIO()) as output:
                    self.assertEqual(checker.check('base'), 0)
                    self.assertIn('0 errors', output.getvalue())
            finally:
                os.chdir(previous)
