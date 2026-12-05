"""runtime/region_sets.c, the mod regions' own field objects (tests/region_sets_check.c): which region stands for a set, the
row a lookup gets for it, and the files that row names.

    python tests/region_sets_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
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


class RegionSetsTest(unittest.TestCase):
    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
    def test_region_sets(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'region_sets_check.exe'
            rt = ROOT / 'runtime'
            # -Wno-bitwise-instead-of-logical: Ubuntu's clang warns on runtime/simd_fp.h (macro FOK, through cpu.h)
            subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', '-Werror', '-Wno-bitwise-instead-of-logical',
                            '-Wno-unknown-warning-option', f'-I{rt}', f'-I{rt / "platform"}',
                            str(ROOT / 'tests/region_sets_check.c'), '-o', str(exe)], check=True)
            run = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertTrue(run.stdout.startswith('ok '), run.stdout)


if __name__ == '__main__':
    unittest.main()
