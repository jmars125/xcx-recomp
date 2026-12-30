"""Build and run tests/creator_fit_check.c: the player's own hairstyle values and their file, creator-fit.txt
(runtime/creator_fit.c), each case in a program run of its own with an empty profile folder. No game files.

Usage: creator_fit_check.py
"""
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests' / 'diff'))
from common import MSYS_BIN, compiler  # noqa: E402

HEAD, HEAD_1 = 'xcx-creator-fit 2\n', 'xcx-creator-fit 1\n'
LIST = 'cdf26da00f3223d9'   # a list of facial hair styles, as the head mod's manifest names it
FACIAL = (f'mustache 0 4 150 100 -100 100 -50 {LIST}\nbeard 6 8 90 -1 2 -3 4 {LIST}\n'
          f'beard 5 5 100 0 -7 0 0 {LIST}\n')
# The case's name in tests/creator_fit_check.c, the file it starts with (None: none) and the file it must leave behind
# (None: none; ...: the file it started with).
CASES = [
    ('values', None, HEAD + 'hair 9 80 90 0 0 0 -50\nhair 0 100 120 1 -20 30 5\n'),
    ('facial', None, HEAD + f'hair 0 3 110 0 0 0 0\nmustache 0 3 120 0 0 0 0 {LIST}\nbeard 0 3 130 0 0 0 -5 {LIST}\n'
     'beard 0 3 140 0 0 0 0 0000000000000001\n'),
    ('facial_read', HEAD + FACIAL, HEAD + FACIAL + 'hair 0 100 130 0 0 0 0\n'),
    # a version 1 file has hair lines only: read, and written as version 2 with the next change
    ('removed', HEAD_1 + 'hair 0 100 120 1 -20 30 5\nhair 1 100 110 0 0 0 0\n', HEAD + 'hair 1 100 110 0 0 0 0\n'),
    ('read', HEAD_1 + 'hair 0 100 120 1 -20 30 5\nhair 13 374 50 -100 100 -100 50\n', ...),
    ('removed', HEAD + 'hair 0 100 120 1 -20 30 5\n', HEAD),
    ('idle', None, HEAD + 'hair 0 100 110 0 0 0 0\n'),
    ('read', HEAD + 'hair 0 100 120 1 -20 30 5\r\nhair 13 374 50 -100 100 -100 50\n', ...),
    # the later of two lines counts; a line that is not ours, outside the limits or too long is dropped at the next write
    ('damaged', HEAD + 'hair 0 100 110 0 0 0 0\nhair 0 100 120 1 -20 30 5\n\nhair 1 100 151 0 0 0 0\nhair 14 100 110 0 0 0 0\n'
     'hair 1 0 110 0 0 0 0\nhair 1 100 110 0 101 0 0\nhair 1 100 110 0 0 0 51\nhair 1 100 110 0 0 0\nhair 1 100 110 0 0 0 0 7\n'
     'hair 1 100 1100000000000000000000 0 0 0 0\nbeard 1 100 110 0 0 0 0\nbeard 1 1 110 0 0 0 0\nbeard 1 1 110 0 0 0 0 cdf2\nmustache 1 5 110 0 0 0 0 ' + LIST +
     f'\nbeard 7 1 110 0 0 0 0 {LIST}\nbeard 1 1 110 0 0 0 0 {LIST}0\nbear 1 1 110 0 0 0 0 {LIST}\nhair 1 100 110 0 0 0 0 {LIST}\n'
     'hair 2 100 100 0 0 0 0\nhair 1 100 110 0 0 0 0' + ' ' * 200 +
     'x\nhair 3 100 110 0 0 0 0', HEAD + 'hair 0 100 120 1 -20 30 5\nhair 3 100 110 0 0 0 0\nhair 4 100 130 0 0 0 0\n'),
    ('refused', 'xcx-creator-fit 3\nhair 0 100 120 1 -20 30 5\n', ...),
    ('idle', '', HEAD + 'hair 0 100 110 0 0 0 0\n'),
    ('refused', HEAD + ''.join(f'hair {i % 14} {100 + i} 110 0 0 0 0\n' for i in range(513)), ...),
    ('full', HEAD + ''.join(f'hair {i % 14} {100 + i} 110 0 0 0 0\n' for i in range(512)),
     HEAD + ''.join(f'hair {i % 14} {100 + i} 110 0 0 0 0\n' for i in range(1, 512)) + 'hair 5 2000 130 0 0 0 0\n'),
    ('no_profile', None, None),
]


def main():
    work = ROOT / 'build' / 'test' / 'creator_fit'
    work.mkdir(parents=True, exist_ok=True)
    exe = work / ('creator_fit_check.exe' if os.name == 'nt' else 'creator_fit_check')
    env = dict(os.environ)
    if os.name == 'nt' and MSYS_BIN.exists():
        env['PATH'] = str(MSYS_BIN) + os.pathsep + env.get('PATH', '')
    rt = ROOT / 'runtime'
    subprocess.check_call([compiler(), '-std=gnu11', '-O1', '-Wall', '-Wextra', '-Werror', '-I', str(rt),
                           str(ROOT / 'tests' / 'creator_fit_check.c'), str(rt / 'creator_fit.c'), '-o', str(exe)], env=env)
    failed = 0
    for i, (name, before, after) in enumerate(CASES):
        profile = work / f'{i}-{name}'
        shutil.rmtree(profile, ignore_errors=True)
        profile.mkdir()
        file = profile / 'creator-fit.txt'
        if before is not None:
            file.write_bytes(before.encode())
        failed += subprocess.run([str(exe), name, str(profile)], env=env).returncode != 0
        got = file.read_bytes().decode() if file.exists() else None
        want = before if after is ... else after
        if got != want:
            failed += 1
            print(f'FAIL {name}: the file is {got!r:.300}\n  not {want!r:.300}')
    print(f'{"FAIL" if failed else "ok"}: {len(CASES)} cases, {failed} failures')
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
