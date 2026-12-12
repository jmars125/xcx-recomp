"""runtime/minimap_tiles.c: the minimap's and map screen's grids grown for mods' tiles and a tile built from a DDS.

Builds tests/minimap_tiles_check.c with the core of runtime/minimap_tiles.c (MINIMAP_TILES_CORE_ONLY) and runs it on a
grid and a tile it makes itself (no game data). XCX_MINIMAP_SEG=<the game's ui/seg/minimap01.seg> also checks that the
game's own grid, grown to its own size, is the same bytes. Needs clang (XCX_CLANG, else clang on PATH, else MSYS2).
"""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class MinimapTilesTest(unittest.TestCase):
    @unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
    def test_core(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('minimap_tiles_check' + ('.exe' if os.name == 'nt' else ''))
            rt = ROOT / 'runtime'
            subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-DMINIMAP_TILES_CORE_ONLY',
                            f'-I{rt}', str(ROOT / 'tests/minimap_tiles_check.c'), str(rt / 'minimap_tiles.c'),
                            str(rt / 'nvn_tex.c'), '-o', str(exe)], check=True)
            seg = os.environ.get('XCX_MINIMAP_SEG')
            run = subprocess.run([str(exe)] + ([seg] if seg else []), capture_output=True, text=True, timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertTrue(run.stdout.rstrip().endswith('ok'), run.stdout)


if __name__ == '__main__':
    unittest.main()
