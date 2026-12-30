"""Build and run tests/creator_modify_check.c: the Modify row of the character creator's Hair tab and its window
(runtime/creator_modify.c) on a made-up UI object, category list and slider. No game files; the game side is checked in the
game (docs/character-creator.md).

Usage: creator_modify_check.py
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests' / 'diff'))
from common import MSYS_BIN, compiler  # noqa: E402


def main():
    work = ROOT / 'build' / 'test' / 'creator_modify'
    work.mkdir(parents=True, exist_ok=True)
    exe = work / ('creator_modify_check.exe' if os.name == 'nt' else 'creator_modify_check')
    env = dict(os.environ)
    if os.name == 'nt' and MSYS_BIN.exists():
        env['PATH'] = str(MSYS_BIN) + os.pathsep + env.get('PATH', '')
    rt = ROOT / 'runtime'
    subprocess.check_call([compiler(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-I', str(rt),
                           str(ROOT / 'tests' / 'creator_modify_check.c'), str(rt / 'creator_modify.c'), '-o', str(exe)], env=env)
    return subprocess.run([str(exe)], env=env).returncode


if __name__ == '__main__':
    sys.exit(main())
