"""Build and run tests/ui_widgets_check.c: shared native layout widget helpers (no game files required).

Usage: ui_widgets_test.py
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
MSYS_BIN = Path(r'C:\msys64\ucrt64\bin')


def compiler():
    if os.environ.get('CC'):
        return os.environ['CC']
    if os.name == 'nt' and (MSYS_BIN / 'clang.exe').exists():
        return str(MSYS_BIN / 'clang.exe')
    return shutil.which('clang') or 'clang'


def main():
    out = ROOT / 'build' / 'test' / 'ui_widgets'
    out.mkdir(parents=True, exist_ok=True)
    exe = out / ('ui_widgets_check.exe' if os.name == 'nt' else 'ui_widgets_check')
    env = dict(os.environ)
    if os.name == 'nt' and MSYS_BIN.exists():
        env['PATH'] = str(MSYS_BIN) + os.pathsep + env.get('PATH', '')
    flags = ['-std=gnu11', '-O1', '-g', '-Wall', '-Wextra', '-Werror']
    if os.name != 'nt':
        flags += ['-fsanitize=address,undefined', '-fno-sanitize-recover=all']
    subprocess.check_call(
        [compiler(), *flags, '-I', str(ROOT / 'runtime'),
         str(ROOT / 'tests' / 'ui_widgets_check.c'),
         str(ROOT / 'runtime' / 'ui_widgets.c'), '-o', str(exe)],
        cwd=ROOT, env=env,
    )
    return subprocess.run([str(exe)], cwd=ROOT, env=env).returncode


if __name__ == '__main__':
    sys.exit(main())
