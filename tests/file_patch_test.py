"""File patches (docs/file-patches.md): tools/file_patch.py makes them, runtime/file_patch.c puts them on the game's
copy. On made-up files: the two agree, a patch adds none of the game's bytes, and a patch for another copy of the file,
or a damaged one, is refused. file_patch_serve (tests/file_patch_serve_check.c): each file built and written once, opens
of other files never waiting on a build, outputs of an earlier start served without writing, damaged ones made again.
    python tests/file_patch_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import random
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import file_patch  # noqa: E402


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def game_file(seed, n=20000):
    """A made-up game file: random words with repeats, as a script's tables have."""
    rnd = random.Random(seed)
    words = [bytes(rnd.randrange(256) for _ in range(rnd.randrange(3, 12))) for _ in range(300)]
    out = bytearray()
    while len(out) < n:
        out += rnd.choice(words) if rnd.random() < 0.7 else bytes(rnd.randrange(256) for _ in range(5))
    return bytes(out[:n])


def changed(src, seed):
    """src with a block inserted, one rewritten, one moved and data appended: what a script edit does."""
    rnd = random.Random(seed)
    d = bytearray(src)
    d[100:104] = b'\x01\x02\x03\x04'                                   # a header word rewritten
    d[5000:5000] = b'our own code ' * 20                               # inserted in the middle
    d[9000:9400] = d[15000:15400]                                      # a section moved
    d += bytes(rnd.randrange(256) for _ in range(700))                 # appended tables
    return bytes(d)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class FilePatch(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = Path(cls.tmp.name)
        cls.exe = cls.dir / ('file_patch_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-O1', '-Wall', '-Werror', str(ROOT / 'tests/file_patch_check.c'), '-o', str(cls.exe)],
                       check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_c(self, src, patch):
        (self.dir / 'src').write_bytes(src)
        (self.dir / 'p').write_bytes(patch)
        r = subprocess.run([str(self.exe), str(self.dir / 'src'), str(self.dir / 'p'), str(self.dir / 'out')],
                           capture_output=True, text=True)
        return r.returncode, r.stdout.strip(), (self.dir / 'out').read_bytes() if r.returncode == 0 else None

    def test_the_runtime_makes_what_the_tool_made(self):
        for seed in range(4):
            with self.subTest(seed=seed):
                src = game_file(seed)
                dst = changed(src, seed)
                p = file_patch.make(src, dst)
                code, line, out = self.run_c(src, p)
                self.assertEqual((code, out), (0, dst), line)
                self.assertEqual(file_patch.apply(src, p), dst)

    def test_a_patch_holds_none_of_the_games_content(self):
        src = game_file(7)
        p = file_patch.make(src, changed(src, 7))
        self.assertLess(file_patch.longest_game_run(src, p), file_patch.MIN_COPY)
        self.assertLess(len(p), 2000)                                  # the game's 20,000 bytes are not in it

    def test_long_runs_of_one_byte_and_moved_blocks(self):
        src = bytes(3000) + game_file(11, 6000) + b'\xff' * 3000
        dst = src[6000:9000] + b'\x07' * 9 + src[:4000] + game_file(12, 500) + src[3000:6000]
        p = file_patch.make(src, dst)
        self.assertEqual(file_patch.apply(src, p), dst)
        self.assertLess(file_patch.longest_game_run(src, p), file_patch.MIN_COPY)

    def test_patches_that_cant_be_used(self):
        src = game_file(3)
        p = file_patch.make(src, changed(src, 3))
        other = bytearray(src)
        other[10] ^= 1
        # a patch whose header names the result its operations would make if they were cut short: refused all the
        # same, by the tool as by the runtime
        head = lambda dst: b'XPAT' + struct.pack('<IIQIQ', 1, len(src), file_patch.fnv64(src), len(dst),
                                                 file_patch.fnv64(dst))
        cases = [
            ('made from another copy', 'another copy', bytes(other), p),
            ('cut short', 'damaged', src, p[:-3]),
            ('another tag', 'not a file patch', src, b'XPAX' + p[4:]),
            ('shorter than the header', 'not a file patch', src, p[:20]),
            ('a copy past the end of the game\'s copy', 'damaged', src,
             head(src[-100:]) + struct.pack('<BII', 1, len(src) - 100, 200)),
            ('an add past the end of the patch', 'damaged', src, head(b'abc') + struct.pack('<BI', 2, 10) + b'abc'),
            ('a cut-off operation', 'damaged', src, head(b'') + struct.pack('<B', 1) + b'\0\0'),
            ('a result past the largest', 'damaged', src,
             b'XPAT' + struct.pack('<IIQIQ', 1, len(src), file_patch.fnv64(src), 1 << 30, 0)),
        ]
        for what, reason, s, patch in cases:
            with self.subTest(what):
                code, line, _ = self.run_c(s, patch)
                self.assertEqual(code, 1, line)
                self.assertIn(reason, line)
                with self.assertRaises(ValueError) as e:
                    file_patch.apply(s, patch)
                self.assertIn(reason, str(e.exception))


GAME_N = 4096   # as tests/file_patch_serve_check.c's made-up game files


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class Serve(unittest.TestCase):
    def test_serve(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = Path(tmp)
            exe = tmp / 'file_patch_serve_check.exe'
            plat = 'win32' if os.name == 'nt' else 'linux'
            libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
            rt = ROOT / 'runtime'
            stub = []
            if os.name != 'nt':   # linux.c's one SDL call, without an SDL3 package (as tests/romfs_mods_test.py)
                sdl = tmp / 'sdl'
                (sdl / 'SDL3').mkdir(parents=True)
                (sdl / 'SDL3' / 'SDL_clipboard.h').write_text(
                    '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *text);\n')
                (sdl / 'sdl_stub.c').write_text(
                    '#include <stdbool.h>\nbool SDL_SetClipboardText(const char *text) { (void)text; return 0; }\n')
                stub = [f'-I{sdl}', str(sdl / 'sdl_stub.c')]
            # no -Werror: the platform files' headers warn on some clang versions (as tests/romfs_mods_test.py)
            subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', f'-I{rt}', f'-I{rt / "platform"}', *stub,
                            str(ROOT / 'tests/file_patch_serve_check.c'), str(rt / f'platform/{plat}.c'),
                            str(rt / 'platform/common.c'), *libs, '-o', str(exe)], check=True)
            patches = tmp / 'patches'
            patches.mkdir()
            for i, key in [(i, f'k{i}') for i in range(300)] + [(7, 'slow'), (7, 'slow2'), (7, 'slow3'), (0, 'd/e/k'),
                                                                 (0, 'empty')]:
                game = bytes((i + j) & 255 for j in range(GAME_N))
                (patches / f'{key}.xpatch').parent.mkdir(parents=True, exist_ok=True)
                result = b'' if key == 'empty' else b'mod!' + game
                (patches / f'{key}.xpatch').write_bytes(file_patch.make(game, result))
            (patches / 'bad.xpatch').write_bytes(b'XPAT' + bytes(40))   # made from no copy of anything
            game0 = bytes(j & 255 for j in range(GAME_N))
            (patches / 'blocked.xpatch').write_bytes(file_patch.make(game0, b'mod!' + game0))   # its result can't be written
            run = subprocess.run([str(exe), str(tmp / 'profile'), str(patches)], capture_output=True, text=True,
                                 timeout=60)
            self.assertEqual(run.returncode, 0, run.stdout + run.stderr)
            self.assertTrue(run.stdout.startswith('ok '), run.stdout)


if __name__ == '__main__':
    unittest.main()
