"""runtime/game_facts.c through tests/game_facts_check.c: what a mod reads of the party, the arts and the classes, that rows, places
and facts there are none of never reach a read, and the names of characters, arts and classes. No game files.

    python tests/game_facts_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one, unless
                                        XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from wasm_draw_test import clang

ROOT = Path(__file__).resolve().parent.parent


class GameFacts(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            exe = Path(tmp) / 'check.exe'
            env = dict(os.environ, PATH=str(Path(cc).parent) + os.pathsep + os.environ.get('PATH', ''))
            subprocess.run([cc, '-O1', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all', '-fsanitize-trap=undefined',
                            '-I', ROOT / 'runtime', ROOT / 'tests' / 'game_facts_check.c', '-o', exe], check=True, env=env)
            r = subprocess.run([exe], capture_output=True, text=True, env=env, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
