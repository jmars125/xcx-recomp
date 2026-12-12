"""Build and run tests/avatar_hair_check.c: the character creator's hairstyle hooks (runtime/avatar_hair.c) and the
creator's UI state (runtime/creator_ui.c) on a made-up UI object, grid, skeletons and hair models, then once more with
XCX_HAIR_FIT=0. No game files; the game side is checked in the game (docs/character-creator.md).

Usage: avatar_hair_check.py
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests' / 'diff'))
from common import MSYS_BIN, compiler  # noqa: E402


def main():
    work = ROOT / 'build' / 'test' / 'avatar_hair'
    work.mkdir(parents=True, exist_ok=True)
    exe = work / ('avatar_hair_check.exe' if os.name == 'nt' else 'avatar_hair_check')
    env = dict(os.environ)
    if os.name == 'nt' and MSYS_BIN.exists():
        env['PATH'] = str(MSYS_BIN) + os.pathsep + env.get('PATH', '')
    rt = ROOT / 'runtime'
    subprocess.check_call([compiler(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-I', str(rt),
                           str(ROOT / 'tests' / 'avatar_hair_check.c'), str(rt / 'avatar_hair.c'), str(rt / 'creator_ui.c'),
                           '-o', str(exe), '-lm'], env=env)
    if subprocess.run([str(exe)], env=env).returncode:
        return 1
    return subprocess.run([str(exe), 'off'], env=dict(env, XCX_HAIR_FIT='0')).returncode


if __name__ == '__main__':
    sys.exit(main())
