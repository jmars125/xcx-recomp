"""runtime/mod_events.c through tests/mod_events_check.c: events reach their listeners in order; actions are checked
when asked for, done only at the game thread's safe point with its registers kept, dropped at a save load, capped per
frame (actions and the game's item adds) and by the queue's size; toasts wait for the field and show one at a time.
runtime/mod_game.c through tests/mod_game_check.c: only the kinds a Lua package wants are listened to, and each event
reaches the queue with its fields named. No game files.

    python tests/mod_events_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one,
                                        unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class ModEvents(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'mod_events'
        work.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for check in ('mod_events_check', 'mod_game_check'):
            exe = work / (check + ('.exe' if os.name == 'nt' else ''))
            for opt in ('-O0', '-O2'):
                # -Wno-bitwise-instead-of-logical: Ubuntu's clang warns on runtime/simd_fp.h (macro FOK, through host.h)
                subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-bitwise-instead-of-logical',
                                '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / (check + '.c')), '-o', str(exe)],
                               check=True, env=env)
                r = subprocess.run([str(exe)], capture_output=True, text=True, env=env, timeout=60)
                print(check, opt, r.stdout.strip().splitlines()[-1] if r.stdout.strip() else '')
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
