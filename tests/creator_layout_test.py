"""runtime/creator_layout.c's edit of the creator's list layout on made-up files (tests/creator_layout_check.c): every
one is refused, and on Linux, built with AddressSanitizer, none reads or writes outside its buffer; and the copy is
served only while a caller wants it. No game files: that
the edit gives the expected file from the game's own copy is checked in the game (docs/creator-layout.md).

    python tests/creator_layout_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class CreatorLayoutTest(unittest.TestCase):
    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
    def test_made_up_layouts_are_refused_and_the_copy_is_claimed_only_while_wanted(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'creator_layout_check.exe'
            rt = ROOT / 'runtime'
            # AddressSanitizer where the toolchain has it (Linux); on Windows the bounds checks run without it
            san = ['-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-g'] if os.name != 'nt' else []
            subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror=implicit-function-declaration',
                            f'-I{rt}', f'-I{rt / "platform"}', *san, str(ROOT / 'tests/creator_layout_check.c'),
                            '-o', str(exe)], check=True)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=120)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertIn('0 edited; edge cases refused; claimed only while wanted', run.stdout)


if __name__ == '__main__':
    unittest.main()
