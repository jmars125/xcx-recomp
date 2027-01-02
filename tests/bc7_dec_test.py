"""runtime/bc7_dec.c (the CPU BC7 decoder ui/game_font.cpp uses for the hair of the player's portrait) against a second, independent decoder
written here from the BC7 format description: random blocks of every mode (0-7, and the reserved all-zero mode byte)
must give the same 16 RGBA texels.

    python tests/bc7_dec_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one, unless
                                     XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import random
import subprocess
import tempfile
import unittest
from pathlib import Path

from wasm_draw_test import clang

ROOT = Path(__file__).resolve().parents[1]

P2 = [0xCCCC, 0x8888, 0xEEEE, 0xECC8, 0xC880, 0xFEEC, 0xFEC8, 0xEC80, 0xC800, 0xFFEC, 0xFE80, 0xE800, 0xFFE8, 0xFF00,
      0xFFF0, 0xF000, 0xF710, 0x008E, 0x7100, 0x08CE, 0x008C, 0x7310, 0x3100, 0x8CCE, 0x088C, 0x3110, 0x6666, 0x366C,
      0x17E8, 0x0FF0, 0x718E, 0x399C, 0xAAAA, 0xF0F0, 0x5A5A, 0x33CC, 0x3C3C, 0x55AA, 0x9696, 0xA55A, 0x73CE, 0x13C8,
      0x324C, 0x3BDC, 0x6996, 0xC33C, 0x9966, 0x0660, 0x0272, 0x04E4, 0x4E40, 0x2720, 0xC936, 0x936C, 0x39C6, 0x639C,
      0x9336, 0x9CC6, 0x817E, 0xE718, 0xCCF0, 0x0FCC, 0x7744, 0xEE22]
P3 = [0xAA685050, 0x6A5A5040, 0x5A5A4200, 0x5450A0A8, 0xA5A50000, 0xA0A05050, 0x5555A0A0, 0x5A5A5050, 0xAA550000,
      0xAA555500, 0xAAAA5500, 0x90909090, 0x94949494, 0xA4A4A4A4, 0xA9A59450, 0x2A0A4250, 0xA5945040, 0x0A425054,
      0xA5A5A500, 0x55A0A0A0, 0xA8A85454, 0x6A6A4040, 0xA4A45000, 0x1A1A0500, 0x0050A4A4, 0xAAA59090, 0x14696914,
      0x69691400, 0xA08585A0, 0xAA821414, 0x50A4A450, 0x6A5A0200, 0xA9A58000, 0x5090A0A8, 0xA8A09050, 0x24242424,
      0x00AA5500, 0x24924924, 0x24499224, 0x50A50A50, 0x500AA550, 0xAAAA4444, 0x66660000, 0xA5A0A5A0, 0x50A050A0,
      0x69286928, 0x44AAAA44, 0x66666600, 0xAA444444, 0x54A854A8, 0x95809580, 0x96969600, 0xA85454A8, 0x80959580,
      0xAA141414, 0x96960000, 0xAAAA1414, 0xA05050A0, 0xA0A5A5A0, 0x96000000, 0x40804080, 0xA9A8A9A8, 0xAAAAAA44,
      0x2A4A5254]
A2 = [15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2,
      15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15]
A3a = [3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3, 3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15,
       8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15, 3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3]
A3b = [15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8, 15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10, 8,
       15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8, 15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3, 15, 15, 8]
W = {2: [0, 21, 43, 64], 3: [0, 9, 18, 27, 37, 46, 55, 64],
     4: [0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64]}
# subsets, partition bits, rotation bits, index-select bits, color bits, alpha bits, endpoint p-bits, shared p-bits,
# index bits, second index bits
MODES = [(3, 4, 0, 0, 4, 0, 1, 0, 3, 0), (2, 6, 0, 0, 6, 0, 0, 1, 3, 0), (3, 6, 0, 0, 5, 0, 0, 0, 2, 0),
         (2, 6, 0, 0, 7, 0, 1, 0, 2, 0), (1, 0, 2, 1, 5, 6, 0, 0, 2, 3), (1, 0, 2, 0, 7, 8, 0, 0, 2, 2),
         (1, 0, 0, 0, 7, 7, 1, 0, 4, 0), (2, 6, 0, 0, 5, 5, 1, 0, 2, 0)]


def ext(v, bits):
    return v if bits >= 8 else (v << (8 - bits)) | (v >> (2 * bits - 8))


def decode(b):
    """One block to 16 (r, g, b, a) texels."""
    v, pos = int.from_bytes(b, 'little'), 0

    def take(n):
        nonlocal pos
        r = (v >> pos) & ((1 << n) - 1)
        pos += n
        return r
    mode = 0
    while mode < 8 and not take(1):
        mode += 1
    if mode == 8:
        return [(0, 0, 0, 0)] * 16
    ns, pb, rb, isb, cb, ab, epb, spb, ib, ib2 = MODES[mode]
    part, rot, sel = take(pb), take(rb), take(isb)
    ep = [[0, 0, 0, 255] for _ in range(ns * 2)]
    for c in range(3):
        for e in ep:
            e[c] = take(cb)
    if ab:
        for e in ep:
            e[3] = take(ab)
    cbits, abits = cb, ab
    if epb:
        for e in ep:
            p = take(1)
            for c in range(4 if ab else 3):
                e[c] = e[c] << 1 | p
        cbits, abits = cbits + 1, abits + (1 if ab else 0)
    elif spb:
        for s in range(ns):
            p = take(1)
            for e in ep[2 * s:2 * s + 2]:
                for c in range(3):
                    e[c] = e[c] << 1 | p
        cbits += 1
    for e in ep:
        for c in range(3):
            e[c] = ext(e[c], cbits)
        e[3] = ext(e[3], abits) if ab else 255
    if ns == 1:
        anchors, sub = {0}, [0] * 16
    elif ns == 2:
        anchors, sub = {0, A2[part]}, [(P2[part] >> i) & 1 for i in range(16)]
    else:
        anchors, sub = {0, A3a[part], A3b[part]}, [(P3[part] >> 2 * i) & 3 for i in range(16)]
    idx = [take(ib - 1 if i in anchors else ib) for i in range(16)]
    idx2 = [take(ib2 - 1 if i == 0 else ib2) for i in range(16)] if ib2 else None
    out = []
    for i in range(16):
        e0, e1 = ep[2 * sub[i]], ep[2 * sub[i] + 1]
        if idx2 is None:
            w = wa = W[ib][idx[i]]
        elif sel == 0:
            w, wa = W[ib][idx[i]], W[ib2][idx2[i]]
        else:
            w, wa = W[ib2][idx2[i]], W[ib][idx[i]]
        px = [((64 - w) * e0[c] + w * e1[c] + 32) >> 6 for c in range(3)]
        px.append(((64 - wa) * e0[3] + wa * e1[3] + 32) >> 6)
        if rot:
            px[rot - 1], px[3] = px[3], px[rot - 1]
        out.append(tuple(px))
    return out


class Bc7Dec(unittest.TestCase):
    def test_random_blocks_of_every_mode(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        rnd = random.Random(7)
        blocks = []
        for mode in range(9):   # 8 = the reserved mode (no bit set in the first byte)
            for _ in range(400):
                b = bytearray(rnd.getrandbits(8) for _ in range(16))
                b[0] = (b[0] & ~((2 << mode) - 1) & 0xFF) | (1 << mode if mode < 8 else 0)
                if mode == 8:
                    b[0] = 0
                blocks.append(bytes(b))
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / ('bc7_dec_check' + ('.exe' if os.name == 'nt' else ''))
            subprocess.run([cc, '-O1', '-Wall', '-Wextra', str(ROOT / 'tests/bc7_dec_check.c'), '-o', str(exe)],
                           check=True)
            got = subprocess.run([str(exe)], input=''.join(b.hex() + '\n' for b in blocks), capture_output=True,
                                 text=True, check=True).stdout.split()
        self.assertEqual(len(got), len(blocks))
        for b, line in zip(blocks, got):
            want = ''.join('%02x%02x%02x%02x' % px for px in decode(b))
            self.assertEqual(line, want, f'block {b.hex()}')


if __name__ == '__main__':
    unittest.main()
