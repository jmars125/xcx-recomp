"""The list of mods (runtime/mod_catalog.h) on its 15-mod fixture: rows, filter, sort, and search over names and settings.

    python tests/mod_catalog_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)

Builds tests/mod_catalog_check.c, which includes the model's files; pure C, no platform layer.
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModCatalogTest(unittest.TestCase):
    def test_model_on_fixture(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('mod_catalog_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([clang(), '-O1', '-Wall', '-Wextra', '-Werror', str(ROOT / 'tests/mod_catalog_check.c'),
                            '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            self.assertIn('ok', r.stdout)


if __name__ == '__main__':
    unittest.main()
