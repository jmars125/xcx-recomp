"""Build and run tests/player_model_check.c: which models in the field are the player's own avatar (runtime/player_model.c)
on a made-up alias region of holder records and requests. No game files; the game side is checked in the game
(docs/character-creator-beards.md, "The field").

Usage: player_model_check.py
"""
import os
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests' / 'diff'))
from common import MSYS_BIN, compiler  # noqa: E402


def main():
    work = ROOT / 'build' / 'test' / 'player_model'
    work.mkdir(parents=True, exist_ok=True)
    exe = work / ('player_model_check.exe' if os.name == 'nt' else 'player_model_check')
    env = dict(os.environ)
    if os.name == 'nt' and MSYS_BIN.exists():
        env['PATH'] = str(MSYS_BIN) + os.pathsep + env.get('PATH', '')
    rt = ROOT / 'runtime'
    subprocess.check_call([compiler(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-I', str(rt),
                           str(ROOT / 'tests' / 'player_model_check.c'), str(rt / 'player_model.c'), '-o', str(exe)],
                          env=env)
    return subprocess.run([str(exe)], env=env).returncode


if __name__ == '__main__':
    sys.exit(main())
