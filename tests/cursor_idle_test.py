"""When the mouse cursor hides for a player on a controller and what shows it again: runtime/cursor_idle.h through
tests/cursor_idle_check.c, and on Windows runtime/input_win.c through tests/cursor_idle_win_check.c.
No game files.

    python tests/cursor_idle_test.py       (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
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


class CursorIdle(unittest.TestCase):
    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'cursor_idle'
        work.mkdir(parents=True, exist_ok=True)
        env = dict(os.environ)
        checks = ['cursor_idle_check']
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
            checks.append('cursor_idle_win_check')
            # without the headers that need Vulkan's: the check declares the few functions it uses of them
            text = (ROOT / 'runtime' / 'input_win.c').read_text(encoding='utf-8')
            for header in ('nvn_api.h', 'ui/menu.h', 'vk.h'):
                self.assertIn(f'#include "{header}"\n', text)
                text = text.replace(f'#include "{header}"\n', '')
            (work / 'input_win_alone.c').write_text(text, encoding='utf-8')
        for name in checks:
            exe = work / (name + ('.exe' if os.name == 'nt' else ''))
            libs = ['-luser32'] if name.endswith('win_check') else []
            for opt in ('-O0', '-O2'):
                subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-c23-extensions',
                                '-I', str(ROOT / 'runtime'), '-I', str(work), str(ROOT / 'tests' / (name + '.c')),
                                '-o', str(exe), *libs], check=True, env=env)
                r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
                self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
                print(opt, r.stdout.splitlines()[-1])


if __name__ == '__main__':
    unittest.main()
