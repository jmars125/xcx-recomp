"""runtime/qr_code.c: every version it makes is read back by the small reader below, which is written from the standard's
tables and shares nothing with the generator, and which checks the error correction bytes too. Release addresses as the
update window makes them are among the texts, up to the longest tag it takes. No game files.

    python tests/qr_code_test.py       (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one,
                                         unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import shutil
import subprocess
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
RELEASES = 'https://github.com/jmars125/xcx-recomp/releases/tag/'

# Level M: version -> the data bytes of each block, error correction bytes per block, alignment square centers
BLOCKS = {1: ([16], 10, []), 2: ([28], 16, [6, 18]), 3: ([44], 26, [6, 22]), 4: ([32] * 2, 18, [6, 26]),
          5: ([43] * 2, 24, [6, 30]), 6: ([27] * 4, 16, [6, 34])}
# The format bits of level M with masks 0 to 7, as printed in the standard's table
FORMATS = [0b101010000010010, 0b101000100100101, 0b101111001111100, 0b101101101001011,
           0b100010111111001, 0b100000011001110, 0b100111110010111, 0b100101010100000]
MASKS = [lambda r, c: (r + c) % 2, lambda r, c: r % 2, lambda r, c: c % 3, lambda r, c: (r + c) % 3,
         lambda r, c: (r // 2 + c // 3) % 2, lambda r, c: (r * c) % 2 + (r * c) % 3,
         lambda r, c: ((r * c) % 2 + (r * c) % 3) % 2, lambda r, c: ((r + c) % 2 + (r * c) % 3) % 2]
FINDER = ['#######', '#.....#', '#.###.#', '#.###.#', '#.###.#', '#.....#', '#######']
ALIGN = ['#####', '#...#', '#.#.#', '#...#', '#####']

EXP = [1]
for _ in range(254):
    EXP.append(EXP[-1] << 1 ^ (0x11D if EXP[-1] & 0x80 else 0))
LOG = {v: i for i, v in enumerate(EXP)}


def format_of(rows):
    """The 15 format bits beside the top left corner, highest bit first."""
    spots = [(8, c) for c in (0, 1, 2, 3, 4, 5, 7, 8)] + [(r, 8) for r in (7, 5, 4, 3, 2, 1, 0)]
    return int(''.join('1' if rows[r][c] == '#' else '0' for r, c in spots), 2)


def read(rows):
    """The text of a QR code given as rows of # and . ; ValueError when anything about it breaks the standard."""
    side = len(rows)
    version = (side - 17) // 4
    blocks, ec, centers = BLOCKS[version]
    if any(len(r) != side for r in rows) or side != 17 + 4 * version:
        raise ValueError('not square')
    m = [[c == '#' for c in r] for r in rows]
    used = [[False] * side for _ in range(side)]

    def expect(top, left, pattern, what):
        for r, line in enumerate(pattern):
            for c, ch in enumerate(line):
                if m[top + r][left + c] != (ch == '#'):
                    raise ValueError(f'{what} at row {top}, column {left}')
                used[top + r][left + c] = True

    for i in range(8, side - 8):
        if m[6][i] != (i % 2 == 0) or m[i][6] != (i % 2 == 0):
            raise ValueError('timing pattern')
        used[6][i] = used[i][6] = True
    for top, left, white_r, white_c in ((0, 0, 7, 7), (0, side - 7, 7, side - 8), (side - 7, 0, side - 8, 7)):
        expect(top, left, FINDER, 'corner square')
        expect(white_r, 0 if left == 0 else side - 8, ['.' * 8], 'white rim')
        expect(0 if top == 0 else side - 8, white_c, ['.'] * 8, 'white rim')
    for r in centers:
        for c in centers:
            if (r, c) not in ((6, 6), (6, side - 7), (side - 7, 6)):
                expect(r - 2, c - 2, ALIGN, 'alignment square')

    # format: beside the top left corner, and again beside the two others, highest bit first
    near = [(8, c) for c in (0, 1, 2, 3, 4, 5, 7, 8)] + [(r, 8) for r in (7, 5, 4, 3, 2, 1, 0)]
    far = [(r, 8) for r in range(side - 1, side - 8, -1)] + [(8, c) for c in range(side - 8, side)]
    values = [int(''.join(str(int(m[r][c])) for r, c in spots), 2) for spots in (near, far)]
    if values[0] != values[1] or not m[side - 8][8]:
        raise ValueError('format bits')
    mask = MASKS[FORMATS.index(values[0])]
    for r, c in near + far + [(side - 8, 8)]:
        used[r][c] = True

    stream, columns = [], [c for c in range(side - 1, 0, -1) if c > 6] + [5, 4, 3, 2, 1, 0]
    for k in range(0, len(columns), 2):
        for r in (range(side) if k // 2 % 2 else range(side - 1, -1, -1)):
            for c in columns[k:k + 2]:
                if not used[r][c]:
                    stream.append(m[r][c] ^ (mask(r, c) == 0))
    total = sum(blocks) + ec * len(blocks)
    if not total * 8 <= len(stream) < total * 8 + 8:
        raise ValueError(f'{len(stream)} data modules for {total} bytes')
    code = [int(''.join(str(int(b)) for b in stream[i * 8:i * 8 + 8]), 2) for i in range(total)]

    # by turns over the blocks, the data and then the check bytes; each block is a multiple of the generator
    out, it = [[] for _ in blocks], iter(code)
    for i in range(max(blocks)):
        for b, n in enumerate(blocks):
            if i < n:
                out[b].append(next(it))
    for i in range(ec):
        for b in out:
            b.append(next(it))
    for b in out:
        for root in range(ec):
            v = 0
            for byte in b:
                v = (EXP[(LOG[v] + root) % 255] if v else 0) ^ byte
            if v:
                raise ValueError('error correction bytes')
    bits = ''.join(f'{byte:08b}' for b, n in zip(out, blocks) for byte in b[:n])
    size = int(bits[4:12], 2)
    if bits[:4] != '0100' or bits[12 + size * 8:16 + size * 8] != '0000':
        raise ValueError('not one run of bytes')
    filler = bits[16 + size * 8:]
    if filler != ('1110110000010001' * len(filler))[:len(filler)]:
        raise ValueError('filler')
    return bytes(int(bits[12 + i * 8:20 + i * 8], 2) for i in range(size)).decode()


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class QrCode(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                raise RuntimeError('no clang (XCX_CLANG)')
            raise unittest.SkipTest('no clang')
        work = ROOT / 'build' / 'test' / 'qr_code'
        work.mkdir(parents=True, exist_ok=True)
        cls.exe = work / ('qr_code_check.exe' if os.name == 'nt' else 'qr_code_check')
        cls.env = dict(os.environ)
        if os.name == 'nt':
            cls.env['PATH'] = str(Path(cc).parent) + os.pathsep + cls.env.get('PATH', '')
        subprocess.run([cc, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-I', str(ROOT / 'runtime'),
                        str(ROOT / 'tests' / 'qr_code_check.c'), str(ROOT / 'runtime' / 'qr_code.c'), '-o', str(cls.exe)],
                       check=True, env=cls.env)

    def codes(self, *texts):
        out = subprocess.run([str(self.exe), *texts], check=True, capture_output=True, text=True, env=self.env).stdout.split('\n')
        for _ in texts:
            side = int(out.pop(0))
            yield [out.pop(0) for _ in range(side)]

    def test_every_length(self):
        """1 to 106 bytes: versions 1 to 6, each the smallest that fits, and every mask is used by some of them."""
        texts = [''.join(chr(33 + (n * 7 + i * i) % 90) for i in range(n)).replace('"', '_').replace('\\', '_') for n in range(1, 107)]
        room = [sum(b) - 2 for b, _, _ in BLOCKS.values()]
        masks = set()
        for text, rows in zip(texts, self.codes(*texts)):
            masks.add(FORMATS.index(format_of(rows)))
            with self.subTest(length=len(text)):
                self.assertEqual(read(rows), text)
                self.assertEqual((len(rows) - 17) // 4, 1 + sum(len(text) > n for n in room))
        self.assertEqual(masks, set(range(8)))

    def test_release_addresses(self):
        # update_check.c takes numeric tags whose version fits UpdRelease.version: 31 characters after the v
        tags = ['v0.3.0', 'v0.2.1', 'v0.2.2.20261226.123456789.999999', 'v' + '.'.join(['999'] * 7 + ['123'])]
        self.assertEqual(len(tags[-1]), 32)
        for tag, rows in zip(tags, self.codes(*[RELEASES + t for t in tags])):
            self.assertEqual(read(rows), RELEASES + tag)

    def test_too_long(self):
        self.assertEqual([len(rows) for rows in self.codes('x' * 107, 'x' * 106)], [0, 41])

    def test_the_reader_refuses_a_damaged_code(self):
        rows = next(self.codes(RELEASES + 'v0.3.0'))
        rows[20] = rows[20][:20] + ('.' if rows[20][20] == '#' else '#') + rows[20][21:]
        with self.assertRaises(ValueError):
            read(rows)


if __name__ == '__main__':
    unittest.main()
