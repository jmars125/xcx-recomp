"""tools/game_check.py on made-up files: the RomFS table reader, whole and damaged, and the starter of tool scripts.

    python tests/game_check_test.py -v
"""
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import game_check  # noqa: E402

NONE = 0xFFFFFFFF


def entry(head, name):
    raw = name.encode()
    return head + struct.pack('<I', len(raw)) + raw + bytes(-len(raw) % 4)


def image(names=('a.bin', 'b.bin'), folder='sub', loop=False, sizes=(3, 4)):
    """A RomFS image: names[0] in the root, names[1] in folder."""
    first = entry(struct.pack('<IIQQI', 0, NONE, 0, sizes[0], NONE), names[0])
    second = entry(struct.pack('<IIQQI', 24, NONE, 16, sizes[1], NONE), names[1])
    root = entry(struct.pack('<5I', 0, NONE, 24, 0, NONE), '')
    sub = entry(struct.pack('<5I', 0, 24 if loop else NONE, NONE, len(first), NONE), folder)
    dirs, files = root + sub, first + second
    data = b'abc' + bytes(13) + b'defg'
    head = struct.pack('<10Q', 80, 80, 0, 80, len(dirs), 80 + len(dirs), 0, 80 + len(dirs), len(files),
                       80 + len(dirs) + len(files))
    return head + dirs + files + data


class IndexRomfs(unittest.TestCase):
    def index(self, blob):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / 'romfs.bin'
            path.write_bytes(blob)
            return game_check.index_romfs(path)

    def test_files(self):
        blob = image()
        found = self.index(blob)
        self.assertEqual([f['path'] for f in found], ['a.bin', 'sub/b.bin'])
        self.assertEqual([blob[f['offset']:f['offset'] + f['size']] for f in found], [b'abc', b'defg'])

    def test_refused(self):
        for error, blob in (('Unsafe path', image(names=('..', 'b'))), ('Unsafe path', image(names=('a/b', 'b'))),
                            ('Empty file name', image(names=('', 'b'))), ('cyclic directory', image(loop=True)),
                            ('out-of-bounds file', image(sizes=(3, 5))), ('RomFS header', b'\x51' + image()[1:]),
                            ('table bounds', image()[:100]), ('Truncated', image()[:40])):
            with self.subTest(error), self.assertRaisesRegex(ValueError, error):
                self.index(blob)


class RunScript(unittest.TestCase):
    def test_siblings_and_arguments(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / 'sibling_module.py').write_text('NAME = "sibling"\n')
            script = Path(tmp) / 'tool.py'
            script.write_text('import sys, sibling_module\n'
                              'if __name__ == "__main__":\n    print(sibling_module.NAME, sys.argv[1:])\n    sys.exit(4)\n')
            r = subprocess.run([sys.executable, '-I', '-c', game_check.RUN_SCRIPT, str(script), '--x', 'y'],
                               capture_output=True, text=True)
        self.assertEqual((r.returncode, r.stdout.strip()), (4, "sibling ['--x', 'y']"))


if __name__ == '__main__':
    unittest.main()
