"""Game models placed by reference (runtime/map_place.c, tools/map_pieces.py place_group) on a small made-up prop
group chunk: no game data.

The chunk has a condition table (an entry of which an instance names at +102) and three props (two with an instance of their own, one without), two models, one render node and three
stream boxes (one around the first instance, one around both, one around neither). Each case runs the C code through
tests/map_place_check.c and the Python twin on the same placements: both must give the same bytes and box, or refuse
with the same reason. Then the result's layout is checked: the placed instances only, a render tree whose top level
stays small, and one stream box per source box that holds a placed prop's instance, however many placements (many
boxes per site crashed the game).

    python tests/map_place_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import map_pieces as mp  # noqa: E402

B = 256                 # base of the group part
PROP_OFF, LOD_OFF, IO, NOFF, NLIST, ST = 96, 120, 240, 464, 496, 504
A_OFF, B_OFF, C_OFF, LIST_A, LIST_B, COND, END = 532, 536, 540, 672, 676, 680, 744
INSTANCES = [(0, (100.0, 0.0, 200.0)), (1, (-50.0, 10.0, 300.0))]   # prop, position
BOXES = [((100.0, 0.0, 200.0), (50.0, 50.0, 50.0)),                  # holds instance 0
         ((0.0, 0.0, 250.0), (200.0, 100.0, 200.0)),                  # holds both
         ((5000.0, 0.0, 5000.0), (10.0, 10.0, 10.0))]                 # holds neither
MODELS = [((5.0, 10.0, 5.0), (-5.0, 0.0, -5.0)), ((3.0, 4.0, 3.0), (-3.0, -2.0, -3.0))]   # max, min
# what the models use (the stream lists name it): model 0 = vertex data 4, materials 0 and 1; model 1 = vertex data 6,
# material 2. Material textures (the group's): 0 -> [0], 1 -> [1, 2], 2 -> [3]; group textures -> map textures 9, none,
# 12, 13. Table A = [4, 5], table B = [9, 13, 12]; every box lists A 0-1 and B 0-2.
X = B + END                                    # the model data, past the group part
MESHES, MH, VL = X, X + 192, X + 192 + 512
MODEL_MESHES, MODEL_VD = [[0, 1], [2]], [4, 6]
MAT_TEX, TEX = [[0], [1, 2], [3]], [9, 0xffff, 12, 13]
TL, TAB_B, LIST_B3, SIZE = VL + 16, VL + 48, VL + 56, VL + 64


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def group_chunk(word14=None, materials=True):
    d = bytearray(SIZE)
    struct.pack_into('<I', d, 12, 64)                       # models block
    struct.pack_into('<II', d, 64 + 24, 32, len(MODELS))    # its list, from the block
    m = 0
    for i, (mx, mn) in enumerate(MODELS):
        struct.pack_into('<II4x3f3f', d, 96 + 68 * i, MESHES + 64 * m - 64, len(MODEL_MESHES[i]), *mx, *mn)
        for mat in MODEL_MESHES[i]:
            struct.pack_into('<H', d, MESHES + 64 * m + 20, mat)
            m += 1
    struct.pack_into('<I', d, 16, MH if materials else 0)  # materials: 3 at MH + 16, their texture lists after
    struct.pack_into('<II', d, MH, 16, len(MAT_TEX))
    r = 16 + 136 * len(MAT_TEX)
    for i, ts in enumerate(MAT_TEX):
        struct.pack_into('<II', d, MH + 16 + 136 * i + 60, r, len(ts))
        for t in ts:
            struct.pack_into('<HH', d, MH + r, t, 0)
            r += 4
    struct.pack_into('<4I', d, 32, TL, len(TEX), VL, len(MODEL_VD))
    for i, v in enumerate(MODEL_VD):
        struct.pack_into('<I', d, VL + 4 * i, v)
    for i, g in enumerate(TEX):
        struct.pack_into('<II', d, TL + 8 * i, i, 0x30000 | g)
    struct.pack_into('<I', d, 24, B)
    w = lambda k, v: struct.pack_into('<I', d, B + 4 * k, v)
    for k, v in ((1, 3), (2, PROP_OFF), (3, 3), (4, LOD_OFF), (5, len(INSTANCES)), (6, IO), (9, 1), (10, NOFF),
                 (11, 1), (14, ST if word14 is None else word14), (19, ST), (16, 1), (17, A_OFF), (20, A_OFF),
                 (22, COND)):
        w(k, v)
    for p in range(3):
        struct.pack_into('<II', d, B + PROP_OFF + 8 * p, p, 1)
        struct.pack_into('<I', d, B + LOD_OFF + 36 * p + 32, p % 2)
    for i, (prop, pos) in enumerate(INSTANCES):
        r = B + IO + 108 * i
        struct.pack_into('<16f', d, r, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, *pos, 1)
        struct.pack_into('<3f3f f', d, r + 64, *pos, pos[0], pos[1] + 5, pos[2], 10.0)
        struct.pack_into('<HHIHH', d, r + 92, prop, 0, 7, 0, i + 1)
    struct.pack_into('<5f2I', d, B + NOFF, 25, 5, 250, 120, 1e6, 0, NLIST)
    struct.pack_into('<I', d, B + NOFF + 28, len(INSTANCES) << 16)
    struct.pack_into('<2I', d, B + NLIST, 0, 1)
    struct.pack_into('<7I', d, B + ST, A_OFF, 2, TAB_B - B, 3, C_OFF, len(BOXES), len(BOXES))
    struct.pack_into('<2H', d, B + A_OFF, 4, 5)
    struct.pack_into('<3H', d, TAB_B, 9, 13, 12)
    for i, (ce, ex) in enumerate(BOXES):
        struct.pack_into('<7f4I', d, B + C_OFF + 44 * i, *ce, *ex, 1.0, LIST_A, LIST_B3 - B, 2 << 16 | 7, 8 << 16 | 3)
    struct.pack_into('<2H', d, B + LIST_A, 0, 1)
    struct.pack_into('<3H', d, LIST_B3, 0, 1, 2)
    # condition table: three entries of 5, 2 and 4 conditions (all naming the same list)
    struct.pack_into('<2I', d, B + COND, COND + 16, 3)
    for e, c in enumerate((5, 2, 4)):
        struct.pack_into('<2I', d, B + COND + 16 + 8 * e, COND + 40, c)
    return bytes(d)


class MapPlaceTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='map_place_test_'))
        cls.exe = None
        if not clang():
            return
        exe = cls.tmp / 'map_place_check.exe'
        rt = ROOT / 'runtime'
        subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', f'-I{rt}', str(ROOT / 'tests/map_place_check.c'),
                        str(rt / 'map_place.c'), *([] if os.name == 'nt' else ['-lm']), '-o', str(exe)], check=True)
        cls.exe = exe
        cls.chunk = cls.tmp / 'chunk.bin'
        cls.chunk.write_bytes(group_chunk())

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def setUp(self):
        if not self.exe:
            self.skipTest('needs clang (MSYS2 UCRT64, or XCX_CLANG)')

    def both(self, places, chunk=None):
        """Runs C and Python on the same placements; returns (chunk, lo, hi, left) or the reason, after checking they
        agree."""
        chunk = chunk or group_chunk()
        self.chunk.write_bytes(chunk)
        places = [(p, mp.f32(x), mp.f32(y), mp.f32(z), mp.f32(yaw), mp.f32(s), b) for p, x, y, z, yaw, s, b in places]
        txt = self.tmp / 'places.txt'
        txt.write_text(''.join('%d %r %r %r %r %r %d\n' % p for p in places))
        out = self.tmp / 'out.bin'
        r = subprocess.run([str(self.exe), str(self.chunk), str(txt), str(out)], capture_output=True, text=True,
                           timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        try:
            py = mp.place_group(chunk, places)
        except mp.PlaceError as e:
            self.assertEqual(r.stdout.strip(), 'REFUSED %s' % e)
            return str(e)
        self.assertTrue(r.stdout.startswith('OK '), r.stdout)
        got = out.read_bytes()
        self.assertEqual(got, bytes(py[0]), 'C and Python chunks differ')
        nums = r.stdout.split()[2:]
        self.assertEqual([mp.f32(float(v)) for v in nums[:6]], [float(v) for v in (*py[1], *py[2])])   # %.9g: a float
        self.assertEqual([int(v) for v in nums[6:]], py[3])
        return got, py[1], py[2], py[3]

    def words(self, d):
        return struct.unpack_from('<24I', d, B)

    def test_one_placement(self):
        d, lo, hi, _ = self.both([(0, 1000, 20, -400, 30, 1, 0)])
        w = self.words(d)
        self.assertEqual(w[5], 1)
        rec = w[6] + B
        self.assertEqual(struct.unpack_from('<3f', d, rec + 64), (1000.0, 20.0, -400.0))
        self.assertEqual(struct.unpack_from('<I', d, rec + 96)[0], 0)        # the copy has no script id
        self.assertEqual(struct.unpack_from('<H', d, rec + 102)[0], 2)       # the entry with the fewest conditions
        for k in (7, 8, 15, 16, 17, 18, 20):
            self.assertEqual(w[k], 0, 'word %d' % k)
        self.assertEqual(w[14], w[19])
        c_n = struct.unpack_from('<I', d, B + w[14] + 20)[0]
        self.assertEqual(c_n, 2)                                            # boxes 0 and 1 hold instance 0
        self.assertLess(lo[0], 1000)
        self.assertGreater(hi[0], 1000)

    def test_turn_scale_and_base(self):
        d, _, _, _ = self.both([(1, 0, 50, 0, 90, 2, 1)])
        rec = self.words(d)[6] + B
        m = struct.unpack_from('<16f', d, rec)
        self.assertAlmostEqual(m[0], 0, places=6)       # x axis turned a quarter, scaled 2
        self.assertAlmostEqual(m[2], -2, places=6)
        self.assertAlmostEqual(m[5], 2, places=6)
        self.assertAlmostEqual(m[13], 54, places=4)     # base: model 1's lowest point (-2, scaled 2) goes to y 50
        self.assertEqual(struct.unpack_from('<f', d, rec + 88)[0], 20.0)   # radius scaled

    def test_many_placements_keep_the_source_boxes(self):
        places = [(i % 2, 3000 + 40 * (i % 6), 0, 3000 + 40 * (i // 6), 12 * i, 1, 1) for i in range(40)]
        d, _, _, _ = self.both(places)
        w = self.words(d)
        self.assertEqual(w[5], 40)
        self.assertEqual(struct.unpack_from('<I', d, B + w[14] + 20)[0], 2)   # box 0 and box 1, never one per copy
        self.assertLessEqual(w[11], 4)                                          # top level of the render tree
        leaves = 0
        for j in range(w[9]):
            k = struct.unpack_from('<I', d, B + w[10] + 32 * j + 28)[0]
            leaves += k >> 16
        self.assertEqual(leaves, 40)                                            # every placement listed once
        # a parent is drawn as far as any child is: sqrt(its draw value) >= a child's + their distance (else a
        # parent over a spread-out site is culled while a child near the camera should show)
        nodes = [struct.unpack_from('<5f3I', d, B + w[10] + 32 * j) for j in range(w[9])]
        for n in nodes:
            nk = n[7] & 0xffff
            for k in struct.unpack_from('<%dH' % nk, d, B + n[5]) if nk else ():
                c = nodes[k]
                far = c[4] ** 0.5 + sum((n[a] - c[a]) ** 2 for a in range(3)) ** 0.5
                self.assertGreaterEqual(n[4] ** 0.5, far * (1 - 1e-6))

    def lists(self, d):
        """Each twin box's (A list values, B list values) as map numbers, and its two kept low/high u16s."""
        w = self.words(d)
        a_off, a_n, b_off, b_n, c_off, c_n = struct.unpack_from('<6I', d, B + w[19])
        out = []
        for i in range(c_n):
            x = B + c_off + 44 * i
            o1, o2, k1, k2 = struct.unpack_from('<4I', d, x + 28)
            A = [struct.unpack_from('<H', d, B + a_off + 2 * v)[0] for v in struct.unpack_from('<%dH' % (k1 >> 16), d, B + o1)]
            Bv = [struct.unpack_from('<H', d, B + b_off + 2 * v)[0] for v in struct.unpack_from('<%dH' % (k2 & 0xffff), d, B + o2)]
            out.append((A, Bv, k1 & 0xffff, k2 >> 16))
        return out

    def test_twin_lists_keep_what_the_placed_models_use(self):
        d, _, _, _ = self.both([(0, 1000, 20, -400, 30, 1, 0)])
        self.assertEqual(self.lists(d), [([4], [9, 12], 7, 8)] * 2)       # model 0: vertex data 4, textures 9 and 12
        d, _, _, _ = self.both([(1, 1000, 20, -400, 30, 1, 0)])
        self.assertEqual(self.lists(d), [([], [13], 7, 8)])                 # model 1: vertex data 6 is in no box
        d, _, _, _ = self.both([(0, 1000, 20, -400, 0, 1, 0), (1, 1100, 20, -400, 0, 1, 0)])
        self.assertEqual(self.lists(d), [([4], [9, 12], 7, 8), ([4], [9, 13, 12], 7, 8)])

    def test_twin_lists_whole_when_the_models_cant_be_read(self):
        d, _, _, _ = self.both([(0, 1000, 20, -400, 30, 1, 0)], group_chunk(materials=False))
        self.assertEqual(self.lists(d), [([4, 5], [9, 13, 12], 7, 8)] * 2)

    def test_numbers_that_dont_round_evenly(self):
        # box centers far from the instances and positions whose differences aren't exact in float, as in the game's
        # groups: C and Python must still agree to the bit
        import random
        for seed in range(6):
            rnd = random.Random(seed)
            chunk = bytearray(group_chunk())
            for i in range(2):
                r = B + IO + 108 * i
                pos = [rnd.uniform(-90, 90) for _ in range(3)]
                struct.pack_into('<3f', chunk, r + 48, *pos)
                struct.pack_into('<3f', chunk, r + 64, *pos)
            for k in range(2):
                struct.pack_into('<6f', chunk, B + C_OFF + 44 * k, *[rnd.uniform(-40, 40) for _ in range(3)],
                                 *[rnd.uniform(150, 300) for _ in range(3)])
            places = [(i % 2, rnd.uniform(-5000, 5000), rnd.uniform(-90, 90), rnd.uniform(-5000, 5000),
                       rnd.uniform(0, 360), rnd.uniform(0.5, 3), i % 2) for i in range(12)]
            d, _, _, _ = self.both(places, bytes(chunk))
            self.assertEqual(self.words(d)[5], 12)

    def test_word_14_left_alone_where_it_is_not_the_table(self):
        d, _, _, _ = self.both([(0, 1000, 20, -400, 30, 1, 0)], group_chunk(word14=1234))
        w = self.words(d)
        self.assertEqual(w[14], 1234)
        self.assertNotEqual(w[19], ST)

    def test_a_placement_that_cant_be_made_is_left_out_alone(self):
        d, _, _, left = self.both([(2, 0, 0, 0, 0, 1, 0), (0, 1000, 20, -400, 30, 1, 0), (0, 0, 0, 0, 0, 0, 0),
                                   (5, 0, 0, 0, 0, 1, 0)])
        self.assertEqual(left, [1, 0, 2, 1])     # no instance, placed, scale out of range, no such prop
        self.assertEqual(self.words(d)[5], 1)
        self.assertEqual(mp.PLACE_LEFT_WHY[1] % 2, 'prop 2 has no instance in this group to place')

    def test_no_placement_is_a_group_that_draws_nothing(self):
        d, lo, hi, left = self.both([])
        w = self.words(d)
        self.assertEqual((w[5], w[9], w[11], left), (0, 0, 0, []))
        self.assertEqual(struct.unpack_from('<I', d, B + w[19] + 20)[0], 0)   # no twins
        self.assertEqual((lo, hi), ([float('inf')] * 3, [float('-inf')] * 3))
        d, _, _, left = self.both([(2, 0, 0, 0, 0, 1, 0)])                      # none can be made: the same
        self.assertEqual((self.words(d)[5], left), (0, [1]))

    def test_source_numbers_out_of_range(self):
        chunk = bytearray(group_chunk())
        struct.pack_into('<f', chunk, B + IO + 88, float('nan'))               # instance 0's radius
        _, _, _, left = self.both([(0, 0, 0, 0, 0, 1, 0), (1, 0, 0, 0, 0, 1, 0)], bytes(chunk))
        self.assertEqual(left, [5, 0])
        chunk = bytearray(group_chunk())
        struct.pack_into('<f', chunk, B + NOFF + 16, -1.0)                     # the leaf's draw value
        _, _, _, left = self.both([(0, 0, 0, 0, 0, 1, 0)], bytes(chunk))
        self.assertEqual(left, [5])
        chunk = bytearray(group_chunk())
        struct.pack_into('<f', chunk, B + C_OFF + 12, 3e38)                    # a stream box's size
        self.assertEqual(self.both([(0, 0, 0, 0, 0, 1, 0)], bytes(chunk)), "a stream box this build doesn't read")

    def test_limits_on_the_source(self):
        chunk = bytearray(group_chunk())
        struct.pack_into('<I', chunk, B + NOFF + 28, 0x7fff << 16)             # a node listing past the chunk's
        struct.pack_into('<I', chunk, B + 4 * 9, 40)                           # 40 such nodes: 1.3 M numbers
        chunk += bytes(40 * 32)
        for j in range(1, 40):
            chunk[B + NOFF + 32 * j:B + NOFF + 32 * j + 32] = chunk[B + NOFF:B + NOFF + 32]
        # (the nodes run past the chunk's other parts, which is fine for the count check that comes first)
        self.assertEqual(self.both([(0, 0, 0, 0, 0, 1, 0)], bytes(chunk)),
                         "a prop group chunk this build doesn't read")
        chunk = bytearray(group_chunk())
        struct.pack_into('<I', chunk, B + 4 * 1, 3)
        struct.pack_into('<I', chunk, B + PROP_OFF + 4, 65)                    # prop 0: 65 LODs
        struct.pack_into('<I', chunk, B + 4 * 3, 70)
        chunk += bytes(70 * 36)
        d, _, _, _ = self.both([(0, 1000, 20, -400, 30, 1, 0)], bytes(chunk))
        self.assertEqual(self.lists(d), [([4, 5], [9, 13, 12], 7, 8)] * 2)    # its twins keep their lists whole


if __name__ == '__main__':
    unittest.main()
