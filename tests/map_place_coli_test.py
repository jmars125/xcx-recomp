"""Collision for game models placed by reference (runtime/map_place_coli.c, tools/map_pieces.py place_coli) on small
made-up collision files: no game data.

The source file has three static bodies at the origin (ground, wall and a third kind the target has no name for), each
a compound of mesh instances: at the first prop's spot its own meshes (one of them six times, turned about +y, so
its compound needs an inner tree node; one turned and stretched), a small mesh there that is another prop's (an
attachment sharing the origin, told apart by bounds), the same mesh at another spot of the prop; at the second prop's
spot a wall and a third-kind mesh. The target has a ground and a wall body. Each case runs the C code through
tests/map_place_coli_check.c and the Python twin: both must give the same bytes, or refuse with the same reason.
Then the result is read back: bodies per placement and kind, compounds shared by placements of one prop at one scale,
each mesh copied once with its triangles unchanged, instance translations relative to the prop, the bodies' spot,
turn, filter and name.

    python tests/map_place_coli_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import math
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
import havok_mesh as hm  # noqa: E402
import map_pieces as mp  # noqa: E402

TYPES = [None, mp.BODY_TYPE, 'hknpCompoundShape', 'hkFreeListArrayElement', 'hknpCompoundShapeData',
         'hkcdSimdTreeNamespace::Node', 'hknpMeshShape', 'hknpMeshShape::ShapeTagTableEntry',
         'hknpMeshShape::GeometrySection', 'hknpAabb8TreeNode', 'hknpMeshShape::GeometrySection::Primitive', 'hkUint8',
         'char', 'hknpShape*', 'char*']
T = {n: i for i, n in enumerate(TYPES) if n}
OBJ, ARR = 0x10 << 24, 0x20 << 24
P, Q, FAR = (100.0, 0.0, 200.0), (-50.0, 10.0, 300.0), (900.0, 0.0, 900.0)   # prop 0's spot, prop 1's, another


def sec(tag, flags, payload):
    return struct.pack('>I4s', (8 + len(payload)) | (flags << 30), tag.encode()) + payload


def types_section(names=TYPES):
    """TST1 (each name NUL-ended, padded with 0xff after the last as the game's files are), TNA1 (a name per type, no
    template arguments), TBDY (the body type: 176 bytes)."""
    tst = b''.join(n.encode() + b'\0' for n in names[1:])
    tst += b'\xff' * (-len(tst) % 4 or 4)
    tna = bytes([len(names)]) + b''.join(bytes([i, 0]) for i in range(len(names) - 1))
    tbdy = bytes([1, 0, 8, 0x80, 176, 16])   # type 1: no parent, flags 8: size 176 (a 2-byte varint), align 16
    return sec('TYPE', 0, sec('TST1', 0, tst) + sec('TNA1', 0, tna) + sec('TBDY', 0, tbdy))


def archive(data, items, patches, types):
    """A '1RAS' archive whose first entry is the tagfile (as the game's collision files), one more entry after it."""
    item = b''.join(struct.pack('<III', *i) for i in items)
    ptch = b''.join(struct.pack('<II', t, len(p)) + struct.pack('<%dI' % len(p), *sorted(p)) for t, p in patches)
    tag = sec('TAG0', 0, sec('SDKV', 0, b'20230200') + sec('DATA', 1, data) + types +
              sec('INDX', 0, sec('ITEM', 0, item) + sec('PTCH', 0, ptch)))
    blobs = [tag, b'IDM\0' + b'm' * 60]
    head = bytearray(160 + 64 * len(blobs))
    head[:16] = b'1RAS' + struct.pack('<III', 0, 0x101, len(blobs))
    head += bytes(-len(head) % 128)
    body, pos = bytearray(), len(head)
    for i, b in enumerate(blobs):
        b = b + bytes(-len(b) % 128)
        struct.pack_into('<II', head, 160 + 64 * i, pos, len(b))
        body += b
        pos += len(b)
    body += bytes(-pos % 2048)
    struct.pack_into('<I', head, 4, len(head) + len(body))
    return bytes(head + body)


def box(lo, hi):
    """A box's 12 triangles."""
    c = [(x, y, z) for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])]
    quads = [(0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3)]
    return [t for a, b, d, e in quads for t in ((c[a], c[b], c[d]), (c[a], c[d], c[e]))]


MESHES = [box((-5, 0, -5), (5, 10, 5)),            # 0: prop 0's body
          box((-0.5, 0.5, -0.5), (0.5, 1.5, 0.5)),  # 1: a small attachment's (another prop at the same spot)
          box((-1, 3, -1), (1, 7, 1)),              # 2: a post
          box((2, 2, -3), (8, 8, 3))]               # 3: a block off to the side


def yaw_q(deg):
    a = math.radians(deg)
    return (0.0, math.sin(a / 2), 0.0, math.cos(a / 2))


TURN = yaw_q(90)
# per body: (filter, name, instances [(mesh, rotation, translation, scale, user data)])
BODIES = [(1, 'ground', [(0, (0, 0, 0, 1), P, (1, 1, 1), 7), (1, (0, 0, 0, 1), P, (1, 1, 1), 0),
                         (0, (0, 0, 0, 1), FAR, (1, 1, 1), 0)] +
           [(3, yaw_q(60 * k), P, (1, 1, 1), k) for k in range(6)] + [(2, TURN, P, (1, 2, 1), 0)]),
          (2, 'wall', [(0, yaw_q(90), P, (1, 1, 1), 0), (2, (0, 0, 0, 1), Q, (1, 1, 1), 3)]),
          (6, 'lodNoDoll', [(0, (0, 0, 0, 1), Q, (1, 1, 1), 0)])]


class Data:
    """A tagfile's data being laid out: items (type | flags, offset, count) and pointer fields per patch type."""

    def __init__(self):
        self.d, self.items, self.ptrs = bytearray(), [(0, 0, 0)], {T['hknpShape*']: [], T['char*']: []}

    def put(self, b, word, count, align=16):
        self.d += bytes(-len(self.d) % align)
        at = len(self.d)
        self.d += b
        self.items.append((word, at, count))
        return len(self.items) - 1, at


def source_layout(types=TYPES, tail=None):
    """(file, where each mesh is). tail: mesh 0 moved to the end of the data, with one more item after it at this
    distance past the data's end."""
    x = Data()
    bat = None
    k, bat = x.put(bytes(176 * len(BODIES)), T[mp.BODY_TYPE] | ARR, len(BODIES))
    mesh_at = []
    for tris in MESHES:   # each mesh shape a block of its own, its parts after it
        blk, its, _ = hm.build(tris)
        x.d += bytes(-len(x.d) % 64)
        base = len(x.d)
        x.d += blk
        for name, o, cnt in its:
            x.items.append((T[name] | (OBJ if name == 'hknpMeshShape' else ARR), base + o, cnt))
        mesh_at.append(base)
    if tail is not None:
        mesh_at[0] = None
    placed = []   # (body, filter, where its instances are, the instances)
    for b, (filt, name, inst) in enumerate(BODIES):
        nk, _ = x.put(name.encode() + b'\0', T['char'] | ARR, len(name) + 1)
        ck, co = x.put(bytes(192), T['hknpCompoundShape'] | OBJ, 1, 64)
        _, ia = x.put(bytes(64 * len(inst)), T['hkFreeListArrayElement'] | ARR, len(inst))
        placed.append((b, filt, ia, inst))
        _, da = x.put(bytes(88), T['hknpCompoundShapeData'] | OBJ, 1)
        _, na = x.put(bytes(256), T['hkcdSimdTreeNamespace::Node'] | ARR, 2, 64)
        for j, (m, q, t, s, ud) in enumerate(inst):
            e = ia + 64 * j
            struct.pack_into('<4f3fB3x3fHH', x.d, e, *q, *t, 0x62, *s, 0, 0xFFFF)
            if mesh_at[m] is not None:
                struct.pack_into('<qQ', x.d, e + 48, mesh_at[m] - (e + 48), ud)
        struct.pack_into('<qiiiI', x.d, co + 72, ia - (co + 72), len(inst), 0, -1, len(inst))
        struct.pack_into('<q', x.d, co + 176, da - (co + 176))
        struct.pack_into('<qi', x.d, da + 56, na - (da + 56), 2)
        r = bat + 176 * b
        struct.pack_into('<Q', x.d, r, ck)
        struct.pack_into('<I', x.d, r + 16, filt)
        struct.pack_into('<Q', x.d, r + 24, nk)
        struct.pack_into('<4f', x.d, r + 64, 0, 0, 0, 1)
        x.ptrs[T['hknpShape*']].append(r)
        x.ptrs[T['char*']].append(r + 24)
    if tail is not None:
        blk, its, _ = hm.build(MESHES[0])
        x.d += bytes(-len(x.d) % 64)
        base = mesh_at[0] = len(x.d)
        x.d += blk
        for name, o, cnt in its:
            x.items.append((T[name] | (OBJ if name == 'hknpMeshShape' else ARR), base + o, cnt))
        for _, _, inst_at, inst in placed:
            for j, (m, q, t, s, ud) in enumerate(inst):
                e = inst_at + 64 * j
                if m == 0:
                    struct.pack_into('<qQ', x.d, e + 48, base - (e + 48), ud)
        x.d += bytes(-len(x.d) % 16)
        x.items.append((T['char'] | ARR, len(x.d) + tail, 1))
    x.d += bytes(-len(x.d) % 16)
    return archive(bytes(x.d), x.items, list(x.ptrs.items()), types_section(types)), mesh_at


def source_file(types=TYPES):
    return source_layout(types)[0]


def target_file(types=TYPES):
    x = Data()
    k, bat = x.put(bytes(176 * 2), T[mp.BODY_TYPE] | ARR, 2)
    for b, name in enumerate(('ground', 'wall')):
        nk, _ = x.put(name.encode() + b'\0', T['char'] | ARR, len(name) + 1)
        ck, _ = x.put(bytes(192), T['hknpCompoundShape'] | OBJ, 1, 64)
        struct.pack_into('<Q8xI4xQ', x.d, bat + 176 * b, ck, b + 1, nk)
        x.ptrs[T['hknpShape*']].append(bat + 176 * b)
        x.ptrs[T['char*']].append(bat + 176 * b + 24)
    x.d += bytes(-len(x.d) % 16)
    return archive(bytes(x.d), x.items, list(x.ptrs.items()), types_section(types))


def view(raw):
    v = mp.coli_view(raw)
    v['fields'] = {(o, ti) for ti, pl in v['patches'] for o in pl}
    return v


def place(prop, at, yaw, scale, frm, sphere, others=()):
    f = mp.f32
    return {'src': 0, 'group': 2, 'prop': prop, 'at': tuple(f(v) for v in at), 'yaw': f(yaw), 'scale': f(scale),
            'from': tuple(f(v) for v in frm), 'sphere': tuple(f(v) for v in sphere),
            'others': [tuple(f(v) for v in o) for o in others]}


ATTACH = (100.0, 1.0, 200.0, 0.5)   # the attachment's sphere at prop 0's spot
PLACES = [place(0, (1000, 20, -400), 30, 1, P, (100, 5, 200, 10), [ATTACH]),   # a: ground + wall
          place(0, (1100, 0, -400), 90, 2, P, (100, 5, 200, 10), [ATTACH]),    # b: twice the size, compounds of its own
          place(1, (1200, 0, -400), 0, 1, Q, (-50, 15, 300, 10)),               # c: wall + the third kind
          place(5, (1300, 0, -400), 0, 1, (7, 7, 7), (7, 7, 7, 1)),             # d: no collision at its spot
          place(0, (1400, 0, -400), 0, 1, P, (100, 5, 200, 10), [ATTACH])]      # e: a's compounds again


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class MapPlaceColiTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix='map_place_coli_test_'))
        cls.exe = None
        if not clang():
            return
        exe = cls.tmp / 'map_place_coli_check.exe'
        rt = ROOT / 'runtime'
        subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', f'-I{rt}', str(ROOT / 'tests/map_place_coli_check.c'),
                        str(rt / 'map_place_coli.c'), *([] if os.name == 'nt' else ['-lm']), '-o', str(exe)],
                       check=True)
        cls.exe = exe

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def setUp(self):
        if not self.exe:
            self.skipTest('needs clang (MSYS2 UCRT64, or XCX_CLANG)')

    def both(self, places, src=None, dst=None):
        """C and Python on the same files and placements: (bodies file, bodies per placement, meshes, compounds) or the
        reason, after checking they agree."""
        src, dst = src or source_file(), dst or target_file()
        fs, fd = self.tmp / 'src.wihkar', self.tmp / 'dst.wihkar'
        fs.write_bytes(src)
        fd.write_bytes(dst)
        txt = self.tmp / 'places.txt'
        txt.write_text(''.join(' '.join(['%d %d %d' % (p['src'], p['group'], p['prop'])] + ['%r' % v for v in (
            list(p['at']) + [p['yaw'], p['scale']] + list(p['from']) + list(p['sphere']))] + [str(len(p['others']))] +
            ['%r' % v for o in p['others'] for v in o]) + '\n' for p in places))
        out = self.tmp / 'out.bin'
        r = subprocess.run([str(self.exe), str(txt), str(out), str(fd), str(fs)], capture_output=True, text=True,
                           timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        try:
            py = mp.place_coli([view(src)], view(dst), places)
        except mp.ColiError as e:
            self.assertEqual(r.stdout.strip(), 'REFUSED ' + e.args[0])
            return e.args[0]
        tok = r.stdout.split()
        self.assertEqual(tok[0], 'OK', r.stdout)
        self.assertEqual([int(v) for v in tok[1:]], [len(py[0] or b''), py[2], py[3]] + py[1])
        self.assertEqual(out.read_bytes(), py[0] or b'')
        return py

    def test_same_bytes_and_layout(self):
        b, bodies, meshes, compounds = self.both(PLACES)
        self.assertEqual(bodies, [2, 2, 2, 0, 2])
        self.assertEqual((meshes, compounds), (3, 6))   # meshes 0, 3 and 2 for prop 0; prop 1 uses 2 and 0 again
        p = mp.read_bodies('placed', b)
        tgt = view(target_file())
        self.assertEqual((p['array'], p['esize'], p['count'], p['over']), (1, 176, 8, []))
        tail, items = p['tail'], p['items']
        words = [w for w, _, _, _ in items]
        # each copied mesh: its item first, its triangles as in the source, at the source's offset modulo 64
        src = view(source_file())
        src_mesh = {o: hm.decode(src['data'], o)[0] for w, o, _ in src['items'] if w == T['hknpMeshShape'] | OBJ}
        copies = [o for w, r, o, _ in items if w == T['hknpMeshShape'] | OBJ]
        self.assertEqual(len(copies), 3)
        for o in copies:
            tris = hm.decode(tail, o)[0]
            self.assertIn(tris, list(src_mesh.values()))
            self.assertEqual(o % 64, [k for k, v in src_mesh.items() if v == tris][0] % 64)
        self.assertEqual(words.count(T['hknpCompoundShape'] | OBJ), 6)
        # the bodies: a's ground and wall, b's, c's wall and third kind, e's (a's compounds again)
        shape = {o // 176: t & 0x7FFFFFFF for ti, r, o, t in p['ptrs'] if ti == T['hknpShape*']}
        name = {o // 176: t for ti, r, o, t in p['ptrs'] if ti == T['char*']}
        recs = p['recs']
        filt = [struct.unpack_from('<I', recs, 176 * j + 16)[0] for j in range(8)]
        self.assertEqual(filt, [1, 2, 1, 2, 2, 6, 1, 2])
        self.assertEqual(shape[6], shape[0])
        self.assertEqual(shape[7], shape[1])
        self.assertNotEqual(shape[2], shape[0])
        gname = struct.unpack_from('<Q', tgt['data'], tgt['items'][1][1] + 24)[0]   # the target's own name items
        wname = struct.unpack_from('<Q', tgt['data'], tgt['items'][1][1] + 176 + 24)[0]
        self.assertEqual([name.get(j) for j in range(8)], [gname, wname, gname, wname, wname, None, gname, wname])
        for j, (at, yaw) in enumerate([((1000, 20, -400), 30), ((1100, 0, -400), 90)]):
            pos = struct.unpack_from('<3f', recs, 176 * 2 * j + 48)
            rot = struct.unpack_from('<4f', recs, 176 * 2 * j + 64)
            self.assertEqual(pos, at)
            self.assertAlmostEqual(rot[1], math.sin(math.radians(yaw) / 2), 6)
            self.assertAlmostEqual(rot[3], math.cos(math.radians(yaw) / 2), 6)
        # a's ground compound: prop 0's 8 instances (not the attachment's, not the one at the other spot), relative to
        # the prop, with an inner node over two leaves of 2 (4 groups of 2)
        co = items[shape[0]][2]
        n = struct.unpack_from('<i', tail, co + 80)[0]
        self.assertEqual((n, tail[co + 28]), (8, 4))
        ia = co + 72 + struct.unpack_from('<q', tail, co + 72)[0]
        ts = [struct.unpack_from('<3f', tail, ia + 64 * j + 16) for j in range(n)]
        self.assertEqual(ts, [(0.0, 0.0, 0.0)] * 8)
        ud = [struct.unpack_from('<Q', tail, ia + 64 * j + 56)[0] for j in range(n)]
        self.assertEqual(ud, [7, 0, 1, 2, 3, 4, 5, 0])
        self.assertEqual(tail[ia + 64 * 7 + 28], 0x62 | 0x04 | 0x08)   # turned and stretched
        da = co + 176 + struct.unpack_from('<q', tail, co + 176)[0]
        self.assertEqual(struct.unpack_from('<i', tail, da + 64)[0], 6)   # node 0, the root, 4 leaves
        # b's: twice the size, the stretched post's scale doubled
        cb = items[shape[2]][2]
        ib = cb + 72 + struct.unpack_from('<q', tail, cb + 72)[0]
        self.assertEqual(struct.unpack_from('<3f', tail, ib + 64 * 7 + 32), (2.0, 4.0, 2.0))
        self.assertEqual(tail[ib + 64 * 7 + 28], 0x62 | 0x04 | 0x08)
        lo, hi = struct.unpack_from('<3f', tail, cb + 112), struct.unpack_from('<3f', tail, cb + 128)
        la, ha = struct.unpack_from('<3f', tail, co + 112), struct.unpack_from('<3f', tail, co + 128)
        self.assertEqual([round(v, 4) for v in lo + hi], [round(2 * v, 4) for v in la + ha])
        # the built file reads back as a tagfile with the bodies in its body array
        built, _ = mp.coli_build(target_file(), [dict(p, align=64)])
        v = mp.coli_view(built)
        self.assertEqual(v['items'][1][2], 2 + 8)

    def test_one_placement_no_collision(self):
        b, bodies, meshes, compounds = self.both([PLACES[3]])
        self.assertEqual((b, bodies, meshes, compounds), (None, [0], 0, 0))

    def test_type_table_differs(self):
        other = list(TYPES)
        other[12] = 'hkStringPtr'
        why = self.both(PLACES[:1], src=source_file(other))
        self.assertEqual(why, "a source collision file's type table differs from mapcoli/ma00a_grd's")

    def test_hostile_source(self):
        # a source file whose item offsets point past its data, or whose shapes hold NaN, infinite or huge numbers: C
        # and Python agree (the same bytes, or the same reason), and neither reads outside the file
        raw = source_file()
        items = raw.index(b'ITEM') + 4
        count = (struct.unpack_from('>I', raw, items - 8)[0] & 0x3FFFFFFF) // 12
        data = raw.index(b'DATA') + 4
        dlen = (struct.unpack_from('>I', raw, data - 8)[0] & 0x3FFFFFFF) - 8
        bad = [struct.pack('<f', v) for v in (float('nan'), float('inf'), float('-inf'), 3e38, -1e20)]
        rnd = random.Random(0x434F4C49)   # 'COLI'
        for k in range(1, count):
            b = bytearray(raw)
            struct.pack_into('<I', b, items + 12 * k + 4, rnd.choice((dlen, dlen + 4096, 0x7FFFFFF0)))
            self.both(PLACES, src=bytes(b))
        for _ in range(60):
            b = bytearray(raw)
            for _ in range(rnd.randint(1, 4)):
                at = data + 4 * rnd.randrange(dlen // 4)
                b[at:at + 4] = rnd.choice(bad)
            self.both(PLACES, src=bytes(b))

    def test_mesh_end_past_the_data(self):
        # the last mesh of the data followed by an item whose offset is past the data's end: the mesh's end is out of
        # range, so the mesh is left out (an item at the very end is fine)
        fine = self.both(PLACES, src=source_layout(tail=0)[0])
        self.assertEqual(fine[1:3], self.both(PLACES)[1:3])
        bad = self.both(PLACES, src=source_layout(tail=4096)[0])
        self.assertLess(bad[2], fine[2])

    def test_mesh_box_out_of_range(self):
        # a mesh whose root box is finite but huge: placed at twice the size it passes the largest float
        raw, mesh_at = source_layout()
        data = raw.index(b'DATA') + 4
        mo = mesh_at[0]
        top = mo + 120 + struct.unpack_from('<i', raw, data + mo + 120)[0]
        b = bytearray(raw)
        struct.pack_into('<f', b, data + top + 128 + 16, 3e38)
        why = self.both(PLACES, src=bytes(b))
        self.assertIn("its collision holds numbers this build doesn't read", why)

    def test_no_body_array(self):
        other = list(TYPES)
        other[1] = 'hknpBodyCinfo'
        why = self.both(PLACES[:1], src=source_file(other), dst=target_file(other))
        self.assertEqual(why, 'mapcoli/ma00a_grd: no body array of 176-byte records')


if __name__ == '__main__':
    unittest.main()
