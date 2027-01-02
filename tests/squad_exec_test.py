"""runtime/squad_exec.c (what a mod decides for a squad member, carried out) on plain memory (tests/squad_exec_check.c), and the foes it is
shown (runtime/squad_view.c, tests/squad_view_check.c), the character the player controls (runtime/squad_control.c and pad_step.c,
tests/squad_control_check.c), and the hooks' registers (runtime/squad_ai.c, tests/squad_hooks_check.c). No game files.

    python tests/squad_exec_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                        one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class SquadExec(unittest.TestCase):
    def test_check(self):
        self.check('squad_exec_check')

    def test_hooks(self):
        self.check('squad_hooks_check')

    def test_control(self):
        self.check('squad_control_check', '-lm')

    def test_view(self):
        self.check('squad_view_check', '-lm')

    def check(self, name, *libs):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'squad_exec'
        work.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opt in ('-O0', '-O2'):
            exe = work / (name + ('.exe' if os.name == 'nt' else ''))
            r = subprocess.run([cc, '-std=gnu17', opt, '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'runtime'),
                                str(ROOT / 'tests' / f'{name}.c'), '-o', str(exe), *libs], capture_output=True, text=True, env=env)
            self.assertEqual(r.returncode, 0, r.stderr[-4000:])
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60)
            print(opt, r.stdout.strip())
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
