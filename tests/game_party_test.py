"""runtime/game_party.c through tests/game_party_check.c: the characters of a made-up save, and that a row, slot or place there is none
of, or no save in play, reads nothing. No game files.

    python tests/game_party_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one, unless
                                        XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from wasm_draw_test import clang

ROOT = Path(__file__).resolve().parent.parent


class GameParty(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            exe = Path(tmp) / 'check.exe'
            env = dict(os.environ, PATH=str(Path(cc).parent) + os.pathsep + os.environ.get('PATH', ''))
            subprocess.run([cc, '-O1', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-bitwise-instead-of-logical', '-fsanitize=undefined', '-fno-sanitize-recover=all', '-fsanitize-trap=undefined',
                            '-I', ROOT / 'runtime', ROOT / 'tests' / 'game_party_check.c', '-o', exe], check=True, env=env)
            r = subprocess.run([exe], capture_output=True, text=True, env=env, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
