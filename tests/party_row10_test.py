"""runtime/party_row10.c, the tenth row of the main menu's sub-list, on a made-up menu (tests/party_row10_check.c), and its hooks: each kind the
generator passes is the one the C code takes. No game files.

    python tests/party_row10_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'recomp'))
import party_row10  # noqa: E402


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class PartyRow10Test(unittest.TestCase):
    @unittest.skipUnless(clang() or os.environ.get('XCX_REQUIRE_CLANG'), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
    def test_check(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'party_row10_check.exe'
            rt = ROOT / 'runtime'
            subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fsanitize-trap=undefined',
                            f'-I{rt}', str(ROOT / 'tests/party_row10_check.c'), '-o', str(exe)], check=True)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual((run.returncode, run.stdout), (0, '0 failures\n'), run.stderr)

    def test_the_kinds(self):
        text = (ROOT / 'runtime/party_row10.h').read_text(encoding='utf-8')
        self.assertEqual(tuple(re.findall(r'^\s+ROW10_(\w+),', text, re.M)), party_row10.KINDS)


if __name__ == '__main__':
    unittest.main()
