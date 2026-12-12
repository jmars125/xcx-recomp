"""Simulated online and the player's saves (docs/sim-online/saves.md): nothing of simulated online goes into the
game's save data, and Online mode Off writes nothing at all.

- tests/sim_online_saves_check.c drives runtime/sim_text.c, the one part that writes a file, with every file call
  recorded: with Online mode on it writes one file per language, <profile>/sim-online/<language>/common_ms.bdat; with it
  Off, none.
- A scan of simulated online's files (runtime/online_route.c, runtime/sim_*.c): file writes only where WRITERS lists
  them, no call into the save file system (runtime/fs_host.c) and no path naming the save data, so a later part that
  writes a file has to say so here.

    python tests/sim_online_saves_test.py   (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; the C check
                                            skips without one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a
                                            failure)
"""
import os
import re
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# The files of simulated online that write a file, and what: each one's files live in <profile>/sim-online/.
WRITERS = {
    'runtime/sim_text.c': '<language>/common_ms.bdat, the text file with our sentences in, rebuilt at every start',
    'runtime/sim_roster.c': "roster.txt, the pool's seed and when it was made",
}
WRITE_CALLS = re.compile(r'\b(plat_file_write\w*|plat_file_mkdir\w*|plat_file_rename\w*|plat_file_delete\w*|'
                         r'plat_file_open\w*|fopen|fwrite|_wfopen|CreateFile\w*|rename|remove|unlink)\s*\(')
SAVE_CALLS = re.compile(r'\b(fs_save\w*|fs_commit\w*|save_commit\w*|mod_state_\w+)\s*\(')
SAVE_PATHS = re.compile(r'"[^"]*\b(save|save-tx)[/\\][^"]*"')


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def ours():
    files = sorted((ROOT / 'runtime').glob('sim_*.c')) + [ROOT / 'runtime' / 'online_route.c']
    return [f for f in files if f.exists()]


def code_lines(path):
    """The file's lines with comments and the text inside string literals kept apart: (number, code, line)."""
    out, block = [], False
    for n, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        code = line
        if block:
            if '*/' not in code:
                continue
            code, block = code.split('*/', 1)[1], False
        code = re.sub(r'/\*.*?\*/', '', code)
        if '/*' in code:
            code, block = code.split('/*', 1)[0], True
        code = code.split('//', 1)[0] if '"' not in code else re.sub(r'//(?=[^"]*$).*', '', code)
        out.append((n, code, line))
    return out


class SimOnlineSaves(unittest.TestCase):
    def test_scan(self):
        bad = []
        for f in ours():
            rel = f.relative_to(ROOT).as_posix()
            for n, code, line in code_lines(f):
                if WRITE_CALLS.search(code) and rel not in WRITERS:
                    bad.append(f'{rel}:{n}: writes a file; list it in WRITERS with what it writes: {line.strip()}')
                if SAVE_CALLS.search(code):
                    bad.append(f'{rel}:{n}: calls into the save file system: {line.strip()}')
                if SAVE_PATHS.search(code):
                    bad.append(f'{rel}:{n}: names a path in the save data: {line.strip()}')
        self.assertFalse(bad, '\n'.join(bad))
        self.assertTrue(ours(), 'no simulated online files found')

    def test_check(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'sim_online_saves'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('sim_online_saves_check.exe' if os.name == 'nt' else 'sim_online_saves_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opt in ('-O0', '-O2'):
            subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-c23-extensions',
                            '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / 'sim_online_saves_check.c'),
                            '-o', str(exe)], check=True, env=env)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
            print(f'{opt}: {r.stdout.strip().splitlines()[-1] if r.stdout.strip() else ""}')
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
