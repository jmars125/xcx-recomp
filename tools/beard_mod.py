#!/usr/bin/env python3
"""Builds the loose RomFS mod that gives every male creator face the same list of mustache and beard styles.

The creator's male faces 0 to 2 have no (or only half) facial hair in their head models, and faces 3 to 6 have one shape of each.
This tool makes the head models of all seven male faces (`fc111002`, `fc121001`, `fc121002`, `fc121003`, `fc131001` to `fc131003`)
carry one extended component per style of one shared list (4 mustaches, 7 beards, see UPPER and LOWER), so runtime/avatar_beard.c
can switch exactly one of them on for the avatar of the creator:

    <out>/romfs/chr/fc/fc111002.wimdo, fc111002.wismt, ...
    <out>/facial-hair-styles.txt          the number of styles of each kind, read by the runtime

A style is the draw of a donor head (a creator face's own mustache or beard, or an NPC head's beard). On the donor's own head it
is an alias of the native draw (a second mesh entry on the same buffers, so it keeps its texture); on every other head the donor's
vertices are added, skinned to the recipient's bones by name and moved along z to follow the recipient's face. The components are
named higeU<n> (mustache n, attached to JU_head) and higeD<n> (beard n, FC_jaw); the game's own names (higeUA..higeDD) keep the
native draws, and a head that lacks one gets the first style under it so the game's own switch still finds a component.

Everything is derived from the user's own game files, which are read from an extracted RomFS folder (the one with
`index.json` and `romfs.bin`, made by tools/extract.py). Nothing from the game is kept in the repository.
Run with Python 3.14 or newer (the archive uses zstd, `compression.zstd`).

    python tools/beard_mod.py --romfs build/extracted/upd/romfs --out build/inst/instance/mods/beards

Formats: the model container is the Xenoblade X Definitive Edition ("legacy", version 10040) MXMD layout as written
down by the MIT-licensed xc3_lib project (xc3_lib/src/mxmd/legacy.rs and msrd.rs); only the layout is used, no code.
docs/character-creator-beards.md explains what is changed and why.
"""
import argparse
import json
import os
import math
import struct
import sys
import zlib

M64 = (1 << 64) - 1
P1, P2, P3, P4, P5 = 11400714785074694791, 14029467366897019727, 1609587929392839161, 9650029242287828579, 2870177450012600261


# ---- game archive (sts.arh/sts.ard inside romfs.bin) ----------------------------------------------------------------------------------------------

def _rotl(x, r):
    return ((x << r) | (x >> (64 - r))) & M64


def xxh64(d, seed=0):
    def rnd(a, i):
        return (_rotl((a + i * P2) & M64, 31) * P1) & M64
    n, p = len(d), 0
    if n >= 32:
        v = [(seed + P1 + P2) & M64, (seed + P2) & M64, seed, (seed - P1) & M64]
        while p + 32 <= n:
            for k in range(4):
                v[k] = rnd(v[k], int.from_bytes(d[p:p + 8], 'little'))
                p += 8
        h = (_rotl(v[0], 1) + _rotl(v[1], 7) + _rotl(v[2], 12) + _rotl(v[3], 18)) & M64
        for k in range(4):
            h = ((h ^ rnd(0, v[k])) * P1 + P4) & M64
    else:
        h = (seed + P5) & M64
    h = (h + n) & M64
    while p + 8 <= n:
        h ^= rnd(0, int.from_bytes(d[p:p + 8], 'little'))
        h = (_rotl(h, 27) * P1 + P4) & M64
        p += 8
    if p + 4 <= n:
        h ^= (int.from_bytes(d[p:p + 4], 'little') * P1) & M64
        h = (_rotl(h, 23) * P2 + P3) & M64
        p += 4
    while p < n:
        h ^= (d[p] * P5) & M64
        h = (_rotl(h, 11) * P1) & M64
        p += 1
    h ^= h >> 33
    h = (h * P2) & M64
    h ^= h >> 29
    h = (h * P3) & M64
    h ^= h >> 32
    return h


class Archive:
    def __init__(self, romfs):
        from compression import zstd
        self.zstd = zstd
        index = json.load(open(os.path.join(romfs, 'index.json')))
        self.files = {f['path']: f for f in index['files']}
        self.rom = open(os.path.join(romfs, 'romfs.bin'), 'rb')
        arh = self.read('sts.arh')
        count = struct.unpack_from('<I', arh, 4)[0]
        pos, self.table = 0, {}
        for i in range(count):
            h, size, unpacked = struct.unpack_from('<QII', arh, 16 + 16 * i)
            self.table[h] = (pos, size, unpacked)
            pos = (pos + size + 15) & ~15

    def read(self, path):
        e = self.files[path]
        self.rom.seek(e['offset'])
        return self.rom.read(e['size'])

    def get(self, path):
        entry = self.table.get(xxh64(path.encode()))
        if not entry:
            raise KeyError(path)
        off, size, unpacked = entry
        e = self.files['sts.ard']
        self.rom.seek(e['offset'] + off)
        data = self.rom.read(size)
        return self.zstd.decompress(data[0x30:]) if unpacked else data


# ---- head model files -----------------------------------------------------------------------------------------------------------------------

def u32(b, o):
    return struct.unpack_from('<I', b, o)[0]


def put32(b, o, v):
    struct.pack_into('<I', b, o, v)


def cstr(b, o):
    return b[o:b.index(b'\0', o)].decode('latin1')


def align(x, a):
    return (x + a - 1) // a * a


# the weight buffer (stream header word `weight_buffer_indices`) a mesh uses, by its flags2
WEIGHT_SLOT = {0x4001: 0, 0x2: 1, 0x8: 3}


class Head:
    """One head model: the wimdo, and the vertex stream (the only xbc1/zlib block) of the wismt."""

    def __init__(self, name, wimdo, wismt):
        self.name, self.w, self.s = name, wimdo, wismt
        assert wimdo[:4] == b'DMXM' and u32(wimdo, 4) == 10040, 'not a version 10040 model'
        self.models, self.materials, self.streaming = u32(wimdo, 8), u32(wimdo, 12), u32(wimdo, 36)
        pos = wismt.find(b'xbc1')
        _, _, csize, self.xbc_hash = struct.unpack_from('<4I', wismt, pos + 4)
        self.xbc_pos = pos
        self.xbc_name = wismt[pos + 20:pos + 48]
        self.vd = zlib.decompress(wismt[pos + 48:pos + 48 + csize])
        m = self.models
        mo, mc = u32(wimdo, m + 24), u32(wimdo, m + 28)
        assert mc == 1
        self.model_at = m + mo
        moff, mcnt = u32(wimdo, self.model_at), u32(wimdo, self.model_at + 4)
        self.meshes = [list(struct.unpack_from('<16I', wimdo, m + moff + 64 * i)) for i in range(mcnt)]
        eo, ec = u32(wimdo, m + 112), u32(wimdo, m + 116)
        self.ext = [(cstr(wimdo, m + u32(wimdo, m + eo + 16 * i)), cstr(wimdo, m + u32(wimdo, m + eo + 16 * i + 4)),
                     u32(wimdo, m + eo + 16 * i + 8), u32(wimdo, m + eo + 16 * i + 12)) for i in range(ec)]
        no, nc = u32(wimdo, m + 100), u32(wimdo, m + 104)
        self.bone_names = [cstr(wimdo, m + no + u32(wimdo, m + no + 4 * i)) for i in range(nc)]
        mo_, mc_ = u32(wimdo, self.materials), u32(wimdo, self.materials + 4)
        self.material_names = [cstr(wimdo, self.materials + u32(wimdo, self.materials + mo_ + 0x88 * i)) for i in range(mc_)]
        vo, vc, io, ic = (u32(self.vd, o) for o in (0, 4, 8, 12))
        self.vbs, self.ibs = [], []
        for i in range(vc):
            off, count, stride, aoff, acount, _ = struct.unpack_from('<6I', self.vd, vo + 24 * i)
            attrs = [struct.unpack_from('<HH', self.vd, aoff + 4 * k) for k in range(acount)]
            self.vbs.append(dict(off=off, count=count, stride=stride, aoff=aoff, attrs=attrs))
        for i in range(ic):
            off, count, a, b = struct.unpack_from('<IIHH', self.vd, io + 12 * i)
            self.ibs.append(dict(off=off, count=count, a=a, b=b))
        sb = self.streaming
        self.entries = [[u32(wimdo, sb + u32(wimdo, sb + 12) + 20 * i + 4 * k) for k in range(5)] for i in range(u32(wimdo, sb + 8))]

    def facial_hair(self):
        """(mesh index, component name, attach bone) of every facial-hair draw (flags1 bit 0x100)."""
        out = []
        for i, me in enumerate(self.meshes):
            if me[0] & 0x100:
                ext = self.ext[(me[8] >> 16) & 0xff]
                out.append((i, ext[0], ext[1]))
        if not out:
            # NPC heads (fc18xxxx) have their facial hair in a plain, always drawn mesh with a "hige" material: it is a
            # beard (mustache and all), so it counts as the lower part
            out = [(i, 'higeDA', 'FC_jaw') for i, me in enumerate(self.meshes) if 'hige' in self.material_names[me[5]].lower()]
        return out


# ---- the low-resolution textures of a head (the Mibl blocks at the end of its vertex stream) ------------------------------------------------------
# They are the same pictures as the streamed full-size textures, only small (32 x 8 for an eyebrow, 32 x 32 for a beard), and tell which parts of
# a material's texture are opaque. BC7 and BC5 in Tegra block-linear order; needs Pillow for the block decoding.
TEXTURE_FORMATS = {77: 7, 75: 5, 66: 1, 68: 3}


def gob_offset(x, y):
    """Byte offset of (byte column x of a 64-byte row, row y of 8) inside a 512-byte GOB."""
    return ((x % 64) // 32) * 256 + ((y % 8) // 2) * 64 + ((x % 32) // 16) * 32 + (y % 2) * 16 + (x % 16)


def deswizzle(data, width_bytes, rows, block_height):
    """Block-linear order (GOBs of 64 x 8 bytes, block_height GOBs tall) to linear rows."""
    gobs_x = (width_bytes + 63) // 64
    out = bytearray(width_bytes * rows)
    for y in range(rows):
        for x in range(width_bytes):
            gob = ((y // 8 // block_height) * gobs_x + x // 64) * block_height + (y // 8) % block_height
            src = gob * 512 + gob_offset(x, y)
            if src < len(data):
                out[y * width_bytes + x] = data[src]
    return bytes(out)


def head_textures(head):
    """[(data start, data end, width, height, format)] of the head's low-resolution textures, in the order the materials index them."""
    import re
    vd, out, start = head.vd, [], head.entries[2][0]
    for m in re.finditer(b'LBIM', vd):
        o = m.start()
        size, w, h, depth, view, fmt, mips, ver = struct.unpack_from('<8I', vd, o - 32)
        out.append((start, o - 36, w, h, fmt))
        start = o + 4
    return out


def material_texture_indexes(head, material):
    w, mt = head.w, head.materials
    base = mt + u32(w, mt) + 0x88 * material
    toff, tcnt = u32(w, base + 0x3c), u32(w, base + 0x40)
    return [struct.unpack_from('<HH', w, mt + toff + 4 * k)[0] for k in range(tcnt)]


def material_alpha(head, material):
    """(width, height, rows of alpha 0..255) of the first texture of `material`, or None when it is not a BC7 texture."""
    from PIL import Image
    idx = material_texture_indexes(head, material)
    texs = head_textures(head)
    if not idx or idx[0] >= len(texs):
        return None
    a, b, w, h, fmt = texs[idx[0]]
    if TEXTURE_FORMATS.get(fmt) != 7 or w < 8:
        return None
    wb, hb = (w + 3) // 4, (h + 3) // 4
    bh = 1
    while bh < 16 and bh * 8 < hb:
        bh *= 2
    lin = deswizzle(head.vd[a:b], wb * 16, hb, bh)
    im = Image.frombytes('RGBA', (w, h), lin, 'bcn', 7)
    px = im.tobytes()
    return w, h, [[px[4 * (y * w + x) + 3] for x in range(w)] for y in range(h)]


def mesh_uv_triangles(head, material):
    """The texture-space triangles of the first mesh that uses `material`."""
    mesh = next(m for m in head.meshes if m[5] == material)
    vb, ib = head.vbs[mesh[2]], head.ibs[mesh[3]]
    idx = struct.unpack_from('<%dH' % ib['count'], head.vd, ib['off'])
    uv = {k: struct.unpack_from('<2f', head.vd, vb['off'] + k * vb['stride'] + 16) for k in set(idx)}
    return [[uv[idx[i + j]] for j in range(3)] for i in range(0, len(idx) - 2, 3)]


def texture_flip(head, material, alpha):
    """True when the mesh's v coordinate counts from the bottom of the picture (the orientation under which the mesh's own triangles land on opaque texels)."""
    w, h, rows = alpha
    best = {}
    for flip in (False, True):
        hit = n = 0
        for t in mesh_uv_triangles(head, material):
            u, v = (sum(p[0] for p in t) / 3, sum(p[1] for p in t) / 3)
            y = int((1 - v if flip else v) * h)
            x = int(u * w)
            if 0 <= x < w and 0 <= y < h:
                n += 1
                hit += rows[y][x] >= 128
        best[flip] = hit / max(1, n)
    return best[True] > best[False]


def interior_texel(alpha):
    """(x, y) of the opaque texel farthest from every transparent one (chamfer distance): the safest single point to sample."""
    w, h, rows = alpha
    INF = 10 ** 6
    d = [[0 if rows[y][x] < 128 else INF for x in range(w)] for y in range(h)]
    for y in range(h):
        for x in range(w):
            for dx, dy in ((-1, 0), (0, -1), (-1, -1), (1, -1)):
                xx, yy = x + dx, y + dy
                if 0 <= xx < w and 0 <= yy < h:
                    d[y][x] = min(d[y][x], d[yy][xx] + 1)
    for y in range(h - 1, -1, -1):
        for x in range(w - 1, -1, -1):
            for dx, dy in ((1, 0), (0, 1), (1, 1), (-1, 1)):
                xx, yy = x + dx, y + dy
                if 0 <= xx < w and 0 <= yy < h:
                    d[y][x] = min(d[y][x], d[yy][xx] + 1)
    return max(((x, y) for y in range(h) for x in range(w)), key=lambda p: (d[p[1]][p[0]], -abs(p[0] - w / 2)))


def blob_rows(alpha):
    """For every texture row with an opaque run of 5 texels or more, the longest run (first, last) shrunk by one texel: [(row, first, last)]."""
    w, h, rows = alpha
    out = []
    for y in range(h):
        best, x = None, 0
        while x < w:
            if rows[y][x] >= 200:
                x0 = x
                while x < w and rows[y][x] >= 200:
                    x += 1
                if best is None or x - x0 > best[1] - best[0] + 1:
                    best = (x0, x - 1)
            else:
                x += 1
        if best and best[1] - best[0] >= 4:
            out.append((y, best[0] + 1, best[1] - 1))
    return out


def component_of(head, mesh_index):
    """(name, bone, 1, 0) of the extended component a facial-hair mesh belongs to."""
    me = head.meshes[mesh_index]
    return head.ext[(me[8] >> 16) & 0xff] if me[0] & 0x100 else ('higeDA', 'FC_jaw', 1, 0)


class Surface:
    """Triangles ((x, y, z) x 3) with a grid over (x, y) so a depth query looks at a few triangles, not all of them."""
    CELL = 0.004

    def __init__(self, tris):
        self.tris, self.grid = tris, {}
        for n, t in enumerate(tris):
            xs, ys = [p[0] for p in t], [p[1] for p in t]
            for ix in range(int(min(xs) // self.CELL), int(max(xs) // self.CELL) + 1):
                for iy in range(int(min(ys) // self.CELL), int(max(ys) // self.CELL) + 1):
                    self.grid.setdefault((ix, iy), []).append(n)


def skin_surface(head):
    """The face skin mesh (flags2 0x4001, the one with the most vertices) as a Surface."""
    best = max((m for m in head.meshes if m[1] == 0x4001), key=lambda m: head.vbs[m[2]]['count'])
    vb, ib = head.vbs[best[2]], head.ibs[best[3]]
    pts = [struct.unpack_from('<3f', head.vd, vb['off'] + k * vb['stride']) for k in range(vb['count'])]
    idx = struct.unpack_from('<%dH' % ib['count'], head.vd, ib['off'])
    return Surface([(pts[idx[i]], pts[idx[i + 1]], pts[idx[i + 2]]) for i in range(0, len(idx) - 2, 3)])


def front_depth(surface, x, y):
    """z of the foremost point of the surface above (x, y), or None when no triangle covers it."""
    best = None
    for n in surface.grid.get((int(x // Surface.CELL), int(y // Surface.CELL)), ()):
        (ax, ay, az), (bx, by, bz), (cx, cy, cz) = surface.tris[n]
        den = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy)
        if abs(den) < 1e-12:
            continue
        u = ((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / den
        v = ((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / den
        if u >= -1e-6 and v >= -1e-6 and u + v <= 1 + 1e-6:
            z = u * az + v * bz + (1 - u - v) * cz
            if best is None or z > best:
                best = z
    return best


class SkinWrap:
    """Nearest-point queries on a head's face skin: where on the skin a point is closest, and which way the skin faces there.
    Used to lay a borrowed style on another face the way it lies on the face it was made for (see transplant, WRAP)."""
    CELL = 0.012

    def __init__(self, head):
        best = max((m for m in head.meshes if m[1] == 0x4001), key=lambda m: head.vbs[m[2]]['count'])
        vb, ib = head.vbs[best[2]], head.ibs[best[3]]
        pts = [struct.unpack_from('<3f', head.vd, vb['off'] + k * vb['stride']) for k in range(vb['count'])]
        idx = struct.unpack_from('<%dH' % ib['count'], head.vd, ib['off'])
        cx = sum(p[0] for p in pts) / len(pts)
        cy = sum(p[1] for p in pts) / len(pts)
        cz = sum(p[2] for p in pts) / len(pts)
        self.tris = []
        for i in range(0, len(idx) - 2, 3):
            a, b, c = pts[idx[i]], pts[idx[i + 1]], pts[idx[i + 2]]
            u, v = [b[k] - a[k] for k in range(3)], [c[k] - a[k] for k in range(3)]
            n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
            ln = math.sqrt(sum(x * x for x in n))
            if ln < 1e-12:
                continue
            n = tuple(x / ln for x in n)
            mid = tuple((a[k] + b[k] + c[k]) / 3 for k in range(3))
            if sum(n[k] * (mid[k] - (cx, cy, cz)[k]) for k in range(3)) < 0:   # the skin faces away from the middle of the head
                n = tuple(-x for x in n)
            rad = max(math.dist(mid, q) for q in (a, b, c))
            self.tris.append((a, b, c, n, mid, rad))
        # a grid over the triangles' boxes, so a query near the skin looks at a few triangles only
        self.cells = {}
        for t, (a, b, c, n, mid, rad) in enumerate(self.tris):
            lo = [int(math.floor(min(q[k] for q in (a, b, c)) / self.CELL)) for k in range(3)]
            hi = [int(math.floor(max(q[k] for q in (a, b, c)) / self.CELL)) for k in range(3)]
            for ix in range(lo[0], hi[0] + 1):
                for iy in range(lo[1], hi[1] + 1):
                    for iz in range(lo[2], hi[2] + 1):
                        self.cells.setdefault((ix, iy, iz), []).append(t)

    @staticmethod
    def _closest(p, a, b, c):
        """The closest point of triangle abc to p (Ericson, Real-Time Collision Detection)."""
        ab, ac, ap = [b[k] - a[k] for k in range(3)], [c[k] - a[k] for k in range(3)], [p[k] - a[k] for k in range(3)]
        dot = lambda u, v: u[0] * v[0] + u[1] * v[1] + u[2] * v[2]
        d1, d2 = dot(ab, ap), dot(ac, ap)
        if d1 <= 0 and d2 <= 0:
            return a
        bp = [p[k] - b[k] for k in range(3)]
        d3, d4 = dot(ab, bp), dot(ac, bp)
        if d3 >= 0 and d4 <= d3:
            return b
        vc = d1 * d4 - d3 * d2
        if vc <= 0 and d1 >= 0 and d3 <= 0:
            t = d1 / (d1 - d3)
            return tuple(a[k] + t * ab[k] for k in range(3))
        cp = [p[k] - c[k] for k in range(3)]
        d5, d6 = dot(ab, cp), dot(ac, cp)
        if d6 >= 0 and d5 <= d6:
            return c
        vb = d5 * d2 - d1 * d6
        if vb <= 0 and d2 >= 0 and d6 <= 0:
            t = d2 / (d2 - d6)
            return tuple(a[k] + t * ac[k] for k in range(3))
        va = d3 * d6 - d5 * d4
        if va <= 0 and (d4 - d3) >= 0 and (d5 - d6) >= 0:
            t = (d4 - d3) / ((d4 - d3) + (d5 - d6))
            return tuple(b[k] + t * (c[k] - b[k]) for k in range(3))
        den = 1.0 / (va + vb + vc)
        v, w = vb * den, vc * den
        return tuple(a[k] + ab[k] * v + ac[k] * w for k in range(3))

    def nearest(self, p):
        """(closest point on the skin, the skin's normal there, distance)"""
        best = None
        ix, iy, iz = (int(math.floor(p[k] / self.CELL)) for k in range(3))
        near = set()
        for dx in (-1, 0, 1):
            for dy in (-1, 0, 1):
                for dz in (-1, 0, 1):
                    near.update(self.cells.get((ix + dx, iy + dy, iz + dz), ()))
        for t in near:
            a, b, c, n, mid, rad = self.tris[t]
            q = self._closest(p, a, b, c)
            d = math.dist(p, q)
            if best is None or d < best[2]:
                best = (q, n, d)
        if best is not None and best[2] <= self.CELL:   # nothing outside the neighbouring cells can be closer
            return best
        for a, b, c, n, mid, rad in self.tris:
            if best is not None and math.dist(p, mid) - rad > best[2]:
                continue
            q = self._closest(p, a, b, c)
            d = math.dist(p, q)
            if best is None or d < best[2]:
                best = (q, n, d)
        return best


# how a borrowed style is laid on another face: None = shift every vertex along z by the difference of the two faces' front depth (the first way);
# a number = "wrap": every vertex keeps its distance from the skin of the face the style was made for, on the skin of the face it is put on,
# and the number is the extra distance in metres that keeps the shape from sinking into the skin between its vertices
WRAP = None
WRAP_CLEAR = 0.0003

# How high the mouth sits on each head, in metres above face 6's. The heads share their chin, but the mouth and the nose above it sit
# 1.8 cm higher on faces 2 and 3 than on face 6, and each facial hair shape is made for the mouth of its own face; on another face it is
# moved by the difference of the two heads' values. Measured by sliding each shape's patch of skin over the other face's skin until the
# depth maps agree (the rest after that is 1.5 to 2.5 mm for the mustaches), then the 42 pair results solved for one value per head.
MOUTH = {'fc111002': 0.0034, 'fc121001': 0.0113, 'fc121002': 0.0172, 'fc121003': 0.0181, 'fc131001': 0.0140, 'fc131002': 0.0129, 'fc131003': 0.0}
MOUTH_ON = True
# the same for the beards: the height of the lower lip (the beard hangs from it), measured on the middle line of each head; the mustaches follow the
# nose and the upper lip (MOUTH). The two differ by up to 4 mm from face to face, and a beard that follows the nose-based value starts on the lower lip.
MOUTH_B = {'fc181060': 0.0080, 'fc111002': 0.0010, 'fc121001': 0.0080, 'fc121002': 0.0140, 'fc121003': 0.0140, 'fc131001': 0.0100, 'fc131002': 0.0100, 'fc131003': 0.0}
CHIN_Y = 1.5395        # the height of the chin underside, the same on every head
LIP_FROM_CHIN = 0.0665 # lower lip above the chin on face 6
BEARD_STRETCH = True   # beards are stretched from the chin so that their top follows the lower lip (MOUTH_B), instead of moved as a whole
BEARD_SHRINK = 1.0     # the beards' height above the chin is multiplied by this on top of the lip stretch (below 1 moves the top away from the lower lip)
BEARD_DROP = 0.0       # extra metres the beards are moved down (tuned by looking at them)
SMOOTH_FIX = 0.006     # the most (metres) a vertex is moved along the skin's normal after the smooth field
SMOOTH = 1e-5          # smoothing of the field that carries a shape from one face to another (0 = off)
CUT_UNDER = False
END_TRIM = 0.004   # metres: the rear end of every beard (each side's last stretch behind the jaw) is cut off this far (a small trim; it does not remove the dark fin some strip beards show behind the jaw angle, see docs Result 15)
GOATEE_CUT = True


def subdivide(verts, tris, levels):
    """Splits every triangle into four, `levels` times: verts {key: 36 vertex bytes}, tris [(key, key, key)].

    A flat triangle between two vertices of a curved face lies under the skin between them; with the edges cut into 2**levels
    parts every vertex is moved to the face's surface on its own, so the shape follows the curve. The middle of an edge takes
    the first end's vertex (weights, normal) and the average position.
    """
    verts = dict(verts)
    nxt = max(verts) + 1
    for _ in range(levels):
        mid, out = {}, []

        def middle(a, b):
            nonlocal nxt
            k = (min(a, b), max(a, b))
            if k not in mid:
                v = bytearray(verts[k[0]])
                pa, pb = struct.unpack_from('<3f', verts[k[0]], 0), struct.unpack_from('<3f', verts[k[1]], 0)
                struct.pack_into('<3f', v, 0, *[(x + y) / 2 for x, y in zip(pa, pb)])
                # texture coordinates (two floats at 16) and the two packed direction words (signed bytes x, y, z, w at 28 and 32) are averaged too
                ta, tb = struct.unpack_from('<2f', verts[k[0]], 16), struct.unpack_from('<2f', verts[k[1]], 16)
                struct.pack_into('<2f', v, 16, *[(x + y) / 2 for x, y in zip(ta, tb)])
                for at in (28, 32):
                    na, nb = struct.unpack_from('<3b', verts[k[0]], at), struct.unpack_from('<3b', verts[k[1]], at)
                    m = [x + y for x, y in zip(na, nb)]
                    ln = math.sqrt(sum(c * c for c in m))
                    if ln > 1e-6:
                        la = math.sqrt(sum(c * c for c in na)) or 127.0
                        struct.pack_into('<3b', v, at, *[max(-127, min(127, int(round(c / ln * la)))) for c in m])
                mid[k] = nxt
                verts[nxt] = v
                nxt += 1
            return mid[k]
        for a, b, c in tris:
            ab, bc, ca = middle(a, b), middle(b, c), middle(c, a)
            out += [(a, ab, ca), (ab, b, bc), (ca, bc, c), (ab, bc, ca)]
        tris = out
    return verts, tris


def tex_to_uv(alpha, flip, x, y):
    w, h, _ = alpha
    return (x + 0.5) / w, ((1 - (y + 0.5) / h) if flip else (y + 0.5) / h)


def flat_uv(head, material):
    """One texture coordinate that is opaque in the material's texture: the texel farthest from the transparent ones. An eyebrow texture is a thin arc, and
    a point chosen from the mesh's own coordinates (their mean) fell beside it on some heads, which made every borrowed shape a ghost there."""
    alpha = material_alpha(head, material)
    if alpha is None:
        tris = mesh_uv_triangles(head, material)
        return (sum(sum(p[0] for p in t) / 3 for t in tris) / len(tris), sum(sum(p[1] for p in t) / 3 for t in tris) / len(tris))
    x, y = interior_texel(alpha)
    return tex_to_uv(alpha, texture_flip(head, material, alpha), x, y)


def spread_uv(head, material):
    """A function (p, q) in the unit square -> texture coordinate that stays inside the opaque blob of the material's texture (a beard texture is the
    picture of one beard on an empty background): q picks one of the texture rows that have an opaque run, p a position along that run. A shape mapped
    this way shows the beard texture's own colour and strands, with the shape's own geometry as its outline. None when the texture is unknown."""
    alpha = material_alpha(head, material)
    rows = blob_rows(alpha) if alpha else []
    if len(rows) < 3:
        return None
    flip = texture_flip(head, material, alpha)

    def uv(p, q):
        r = rows[min(len(rows) - 1, int(max(0.0, min(1.0, q)) * (len(rows) - 1) + 0.5))]
        return tex_to_uv(alpha, flip, r[1] + max(0.0, min(1.0, p)) * (r[2] - r[1]), r[0])
    return uv


def chin_front(head):
    """The height of the bottom of the chin's front (the lowest skin point on the middle line more than 45 mm forward): it differs by up to 17 mm between the heads
    (face 2 1.5729 m, face 6 1.5560 m), unlike the chin's underside at the neck (CHIN_Y), which the beards must not be anchored on."""
    if not hasattr(head, '_chin_front'):
        best = max((m for m in head.meshes if m[1] == 0x4001), key=lambda m: head.vbs[m[2]]['count'])
        vb = head.vbs[best[2]]
        pts = [struct.unpack_from('<3f', head.vd, vb['off'] + k * vb['stride']) for k in range(vb['count'])]
        head._chin_front = min(p[1] for p in pts if abs(p[0]) < 0.015 and p[2] > 0.045 and p[1] > 1.50)
    return head._chin_front


def transplant(recipient, parts, aliases, material, extra_z=0.0, levels=0, spread=False, keep_uv=False, w_in=None, add_tex=()):
    """Returns (wimdo, wismt) of `recipient` with facial-hair meshes added.

    parts: dicts {D: donor head, mesh: its mesh index, comps: the components (name, bone, a, b) the draw belongs to, flat: one
    texture coordinate}; the donor's vertices are added to the recipient and one mesh entry per component refers to them.
    aliases: (the recipient's own mesh index, comps): more mesh entries on the buffers and material the mesh already has.
    The added draws use the recipient's material number `material` (its own beard material or its eyebrow material, which
    take the hair colour), or the part's own 'material' entry. keep_uv keeps the donor's texture coordinates (the added material then
    wears the donor's own texture); w_in is the recipient's wimdo with the materials that were added to it (add_donor_materials);
    add_tex lists the donor textures those materials use, as (donor head, texture index) in the order of their new indices.
    """
    R = recipient
    # a donor draw sits on the donor's face surface; the recipient's face is shaped differently (face 0's upper lip lies up to
    # 2 cm behind face 3's), so every added vertex moves along z by the difference of the two surfaces at its (x, y)
    skin_r = skin_surface(R)
    wrap_r = SkinWrap(R) if WRAP is not None else None
    w, vd = bytearray(w_in if w_in is not None else R.w), bytearray(R.vd)
    donor_cache = {}

    def donor_info(D):
        if id(D) not in donor_cache:
            donor_cache[id(D)] = ({i: R.bone_names.index(n) for i, n in enumerate(D.bone_names) if n in R.bone_names}, skin_surface(D), SkinWrap(D) if WRAP is not None else None)
        return donor_cache[id(D)]

    wbi = list(struct.unpack_from('<6H', vd, 16))
    vb_desc = [struct.unpack_from('<6I', vd, u32(vd, 0) + 24 * i) for i in range(len(R.vbs))]
    ib_desc = [struct.unpack_from('<IIHH', vd, u32(vd, 8) + 12 * i) for i in range(len(R.ibs))]
    ends = [0x1000]
    for v in R.vbs:
        ends += [v['off'] + v['count'] * v['stride'], v['aoff'] + 4 * len(v['attrs'])]
    ends += [v['off'] + v['count'] * 2 for v in R.ibs]
    pos = align(max(ends), 16)
    writes = []

    def place(data):
        nonlocal pos
        at = pos
        writes.append((at, bytes(data)))
        pos = align(at + len(data), 16)
        return at

    # donor weight entries are appended to the recipient's weight buffer, with the bone bytes mapped by name
    added, remap = {}, {}

    def weight(D, bone_map, slot, old):
        if (id(D), slot, old) in remap:
            return remap[(id(D), slot, old)]
        src = D.vbs[struct.unpack_from('<6H', D.vd, 16)[slot]]
        raw = bytearray(D.vd[src['off'] + 16 * old:src['off'] + 16 * old + 16])
        for k in range(12, 16):
            if raw[k] in bone_map:
                raw[k] = bone_map[raw[k]]
            elif raw[k]:
                raise ValueError('bone %s is not in %s' % (D.bone_names[raw[k]], R.name))
        base = R.vbs[wbi[slot]]['count'] + len(added.setdefault(slot, bytearray())) // 16
        added[slot] += raw
        remap[(id(D), slot, old)] = base
        return base

    exts, new_meshes = list(R.ext), []

    def ext_index(comp):
        names = [e[:2] for e in exts]
        if comp[:2] not in names:
            exts.append(comp)
            names.append(comp[:2])
        return names.index(comp[:2])

    brow_flat = None if keep_uv else flat_uv(R, material)
    brow_spread = spread_uv(R, material) if spread and not keep_uv else None
    for P in parts:
        D, part = P['D'], P['mesh']
        bone_map, skin_d, wrap_d = donor_info(D)
        me = D.meshes[part]
        vb, ib = D.vbs[me[2]], D.ibs[me[3]]
        idx = struct.unpack_from('<%dH' % ib['count'], D.vd, ib['off'])
        raw_verts = {k: bytearray(D.vd[vb['off'] + k * vb['stride']:vb['off'] + (k + 1) * vb['stride']]) for k in set(idx)}
        orig_keys = sorted(raw_verts)
        if levels:   # a borrowed shape: cut into small triangles so it can follow the recipient's face
            raw_verts, tris = subdivide(raw_verts, [tuple(idx[i:i + 3]) for i in range(0, len(idx) - 2, 3)], levels)
            idx = [k for t in tris for k in t]
            assert len(raw_verts) < 65536
        used = sorted(raw_verts)
        local = {o: n for n, o in enumerate(used)}
        slot = WEIGHT_SLOT[me[1]]
        # per vertex: the recipient's front depth minus the donor's at the same (x, y); where either face has no skin
        # there (the chin's underside), the part's median shift is used
        shifts = []
        for k in used:
            x, y = struct.unpack_from('<2f', raw_verts[k], 0)
            zr, zd = front_depth(skin_r, x, y), front_depth(skin_d, x, y)
            shifts.append(None if zr is None or zd is None else max(-0.03, min(0.03, zr - zd)))
        known = sorted(v for v in shifts if v is not None)
        median = known[len(known) // 2] if known else 0.0
        shift_of = {k: (median if v is None else v) + extra_z for k, v in zip(used, shifts)}
        wrapped = {}
        if WRAP is not None:
            # each vertex goes to the point of the recipient's skin that is closest to the point of the donor's skin it lies on, at the same distance
            # from the skin (the donor's styles lie 0.4 to 0.8 mm off it) plus WRAP
            # the mouth of the recipient is higher or lower than the donor's: the shape moves up or down by the difference (MOUTH) first
            is_beard = P['comps'][0][0].startswith('hige') and P['comps'][0][0][4:5] == 'D'
            table = MOUTH_B if is_beard else MOUTH
            dy = (table.get(R.name, 0.0) - table.get(D.name, 0.0) - (BEARD_DROP if is_beard else 0.0)) if MOUTH_ON else 0.0
            if is_beard and BEARD_STRETCH and MOUTH_ON:
                # the beard is stretched between the bottom of the chin's front and the lower lip of each face, so it ends on the tip of the chin of the recipient as it does on
                # the donor's, and starts under the lower lip as it does there
                chin_d, chin_r = chin_front(D), chin_front(R)
                lip_d = CHIN_Y + LIP_FROM_CHIN + MOUTH_B.get(D.name, 0.0)
                lip_r = CHIN_Y + LIP_FROM_CHIN + MOUTH_B.get(R.name, 0.0)
                sc = (lip_r - chin_r) / (lip_d - chin_d) * BEARD_SHRINK

                def dyf(y):
                    return chin_r + (y - chin_d) * sc - y - BEARD_DROP
            else:
                def dyf(y):
                    return dy
            for k in used:
                p = struct.unpack_from('<3f', raw_verts[k], 0)
                qd, nd, dd = wrap_d.nearest(p)
                off = sum((p[a] - qd[a]) * nd[a] for a in range(3))
                off = max(0.0, min(0.01, off)) + WRAP
                # where the donor's skin faces front (the mouth and chin front) the vertex stays at its (x, y) and rides the recipient's surface
                # there: the nearest point would slide it into a crease of a differently shaped face. Elsewhere it goes to the nearest point. Between
                # the two (normal z 0.3 to 0.7) the two places are blended, so the shape has no step where one rule hands over to the other (a step
                # tore the beard open and the skin showed through)
                zr = front_depth(skin_r, p[0], p[1] + dyf(p[1])) if nd[2] > 0.3 else None
                wt = 0.0
                if zr is not None:
                    t = min(1.0, max(0.0, (nd[2] - 0.3) / 0.4))
                    wt = t * t * (3 - 2 * t)
                near = None
                if wt < 1.0:
                    qs = qd
                    if abs(dyf(qd[1])) > 0.0005:
                        zr2, zd2 = front_depth(skin_r, qd[0], qd[1] + dyf(qd[1])), front_depth(skin_d, qd[0], qd[1])
                        dz = 0.0 if zr2 is None or zd2 is None else max(-0.03, min(0.03, zr2 - zd2))
                        qs = (qd[0], qd[1] + dyf(qd[1]), qd[2] + dz)
                    qr, nr, _ = wrap_r.nearest(qs)
                    near = tuple(qr[a] + nr[a] * off for a in range(3))
                front = (p[0], p[1] + dyf(p[1]), zr + off) if zr is not None else None
                if front is None:
                    wrapped[k] = near
                elif near is None:
                    wrapped[k] = front
                else:
                    wrapped[k] = tuple(near[a] * (1 - wt) + front[a] * wt for a in range(3))
            # a vertex that ended up floating (more than 0.8 mm farther off the recipient's skin than it was off the donor's: the donor's sideburn
            # reaches over the jaw into a place where the recipient's face is further in) is put back on the skin at its own distance; left alone it
            # hung in the air as a dark shelf
            for k in used:
                pk = struct.unpack_from('<3f', raw_verts[k], 0)
                qdk, ndk, _ = wrap_d.nearest(pk)
                offk = max(0.0, min(0.01, sum((pk[a] - qdk[a]) * ndk[a] for a in range(3)))) + WRAP
                qs, ns, _ = wrap_r.nearest(wrapped[k])
                sd = sum((wrapped[k][a] - qs[a]) * ns[a] for a in range(3))
                if sd > offk + 0.0008:
                    wrapped[k] = tuple(qs[a] + ns[a] * offk for a in range(3))
            # the places above come from rules that treat each vertex alone, so neighbours can land at different distances apart than they were: the
            # hair of a beard came out stretched into streaks behind the jaw and cracks opened along the lower rim. The shape is carried over by one smooth
            # field instead: a thin-plate spline through the places of the original (not cut) vertices, smoothed so it cannot follow every jump, then the
            # vertices are only nudged (at most 3 mm) along the skin's normal to the distance they had from the donor's skin.
            if SMOOTH > 0:
                import numpy as np
                from scipy.interpolate import RBFInterpolator
                p0 = np.array([struct.unpack_from('<3f', raw_verts[k], 0) for k in orig_keys])
                w0 = np.array([wrapped[k] for k in orig_keys])
                field = RBFInterpolator(p0, w0 - p0, kernel='thin_plate_spline', smoothing=SMOOTH)
                pa = np.array([struct.unpack_from('<3f', raw_verts[k], 0) for k in used])
                qa = pa + field(pa)
                for i, k in enumerate(used):
                    q = tuple(float(c) for c in qa[i])
                    qdk, ndk, _ = wrap_d.nearest(tuple(float(c) for c in pa[i]))
                    offk = max(0.0, min(0.01, sum((pa[i][a] - qdk[a]) * ndk[a] for a in range(3)))) + WRAP
                    qs, ns, _ = wrap_r.nearest(q)
                    sd = sum((q[a] - qs[a]) * ns[a] for a in range(3))
                    err = max(-SMOOTH_FIX, min(SMOOTH_FIX, offk - sd))
                    wrapped[k] = tuple(q[a] + ns[a] * err for a in range(3))
            # a flat triangle between vertices of a curved face dips under the skin between them: where the middle of a triangle or of one of its
            # edges is closer than WRAP_CLEAR to the skin (or under it), its three vertices are lifted off the skin by the difference
            tri_list = [tuple(idx[i:i + 3]) for i in range(0, len(idx) - 2, 3)]
            lifted = {k: 0.0 for k in used}
            for _ in range(12):
                moved = False
                for t in tri_list:
                    pts = [wrapped[k] for k in t]
                    samples = [tuple(sum(q[a] for q in pts) / 3 for a in range(3))] + \
                              [tuple((pts[i][a] + pts[(i + 1) % 3][a]) / 2 for a in range(3)) for i in range(3)]
                    for smp in samples:
                        qs, ns, _ = wrap_r.nearest(smp)
                        sd = sum((smp[a] - qs[a]) * ns[a] for a in range(3))
                        if sd < WRAP_CLEAR:
                            lift = WRAP_CLEAR - sd
                            for k in t:
                                step = min(lift, 0.0015 - lifted[k])
                                if step > 1e-6:
                                    wrapped[k] = tuple(wrapped[k][a] + ns[a] * step for a in range(3))
                                    lifted[k] += step
                                    moved = True
                if not moved:
                    break
            # the NPC goatee is a small patch of hair whose underside, laid on the underside of another chin, crumples into a flap that hangs behind the chin:
            # the triangles that lie wholly on skin facing down (normal y below -0.6) are left out of it (they are only the part under the chin)
            if D.name == 'fc181060' and GOATEE_CUT:
                nrm_y = {k: wrap_r.nearest(wrapped[k])[1][1] for k in used}
                keep = [tuple(idx[i:i + 3]) for i in range(0, len(idx) - 2, 3)]
                keep = [tr for tr in keep if not all(nrm_y[k] < -0.6 for k in tr)]
                # the cut leaves a second, smaller island of triangles hanging under the jaw on the neck: only the largest connected piece is kept
                parent = {}

                def find(a):
                    while parent.setdefault(a, a) != a:
                        parent[a] = parent[parent[a]]
                        a = parent[a]
                    return a
                for tr in keep:
                    parent[find(tr[0])] = find(tr[1])
                    parent[find(tr[1])] = find(tr[2])
                size = {}
                for tr in keep:
                    size[find(tr[0])] = size.get(find(tr[0]), 0) + 1
                biggest = max(size.values())
                idx = [k for tr in keep if size[find(tr[0])] >= biggest * 0.5 for k in tr]
            # where the shape lies on skin that faces down (the underside of the jaw, which the creator's neck partly covers) it was seen from the side as a
            # dark shelf sticking out behind the chin: those vertices are sunk 2 mm into the skin, the more the more the skin faces down (normal y from
            # -0.55 to -0.9), so the neck or the skin hides that part and the shape ends along a smooth line instead of a ledge. (Dropping the
            # triangles there left stair-stepped holes through which the skin showed.)
            if CUT_UNDER:
                for k in used:
                    qs, ns, _ = wrap_r.nearest(wrapped[k])
                    tt = min(1.0, max(0.0, (-0.55 - ns[1]) / 0.35))
                    # only behind the chin: along the front of the chin (z above 45 mm) the underside stays covered
                    fz = min(1.0, max(0.0, (0.045 - wrapped[k][2]) / 0.02))
                    tt *= fz
                    if tt > 0.0:
                        tt = tt * tt * (3 - 2 * tt)
                        sd = sum((wrapped[k][a] - qs[a]) * ns[a] for a in range(3))
                        wrapped[k] = tuple(qs[a] + ns[a] * (sd * (1 - tt) - 0.002 * tt) for a in range(3))
            if END_TRIM > 0 and is_beard and D.name != 'fc181060':
                tris = [tuple(idx[i:i + 3]) for i in range(0, len(idx) - 2, 3)]
                for side in (1, -1):
                    zs = [wrapped[k][2] for k in used if side * wrapped[k][0] > 0.02]
                    if zs:
                        z0 = min(zs) + END_TRIM
                        tris = [tr for tr in tris if not all(side * wrapped[k][0] > 0.02 and wrapped[k][2] < z0 for k in tr)]
                idx = [k for tr in tris for k in tr]
        # vertices no triangle uses any more (after the cuts above) are not written
        used = sorted(set(idx))
        local = {o: n for n, o in enumerate(used)}
        # the mustache's own texture coordinates (a corner of face 3's beard texture) fall on the transparent part of the
        # eyebrow texture it has to wear here, so it samples the middle of the eyebrow instead; the beard's work as they are
        use_flat = P['flat'] and not keep_uv
        xs = [struct.unpack_from('<f', raw_verts[k], 0)[0] for k in used]
        ys = [struct.unpack_from('<f', raw_verts[k], 4)[0] for k in used]
        x0, x1, y0, y1 = min(xs), max(xs), min(ys), max(ys)
        verts = bytearray()
        for k in used:
            v = bytearray(raw_verts[k])
            assert vb['attrs'][0] == (0, 12) and vb['attrs'][1] == (3, 4)   # position, then the weight index
            put32(v, 12, weight(D, bone_map, slot, u32(v, 12)))
            if WRAP is not None:
                struct.pack_into('<3f', v, 0, *wrapped[k])
            else:
                struct.pack_into('<f', v, 8, struct.unpack_from('<f', v, 8)[0] + shift_of[k])
            if use_flat:
                assert vb['attrs'][2] == (5, 8)
                if brow_spread:
                    x, y = struct.unpack_from('<2f', raw_verts[k], 0)
                    uvv = brow_spread((x - x0) / max(1e-6, x1 - x0), (y - y0) / max(1e-6, y1 - y0))
                else:
                    uvv = brow_flat
                struct.pack_into('<2f', v, 16, *uvv)
            verts += v
        aoff = place(b''.join(struct.pack('<HH', t, s) for t, s in vb['attrs']))
        vb_desc.append((place(verts), len(used), vb['stride'], aoff, len(vb['attrs']), 0))
        for comp in P['comps']:
            # every mesh has an index buffer of its own: the game keeps per-index-buffer state, and two meshes on one buffer made it crash
            ib_desc.append((place(struct.pack('<%dH' % len(idx), *[local[i] for i in idx])), len(idx), 0, 0))
            raw = list(me)
            raw[0] |= 0x100   # a facial-hair draw (an NPC's beard mesh is a plain one)
            raw[2], raw[3], raw[5] = len(vb_desc) - 1, len(ib_desc) - 1, P.get('material', material)
            raw[8] = (raw[8] & ~0xff0000) | (ext_index(comp) << 16)
            raw[10] = 0
            new_meshes.append(raw)
    for mesh, comps in aliases:
        for comp in comps:
            raw = list(R.meshes[mesh])
            src = R.ibs[raw[3]]
            ib_desc.append((place(bytes(R.vd[src['off']:src['off'] + src['count'] * 2])), src['count'], src['a'], src['b']))
            raw[3] = len(ib_desc) - 1
            raw[8] = (raw[8] & ~0xff0000) | (ext_index(comp) << 16)
            new_meshes.append(raw)
    for slot, extra in added.items():
        old = R.vbs[wbi[slot]]
        data = bytes(R.vd[old['off']:old['off'] + old['count'] * 16]) + bytes(extra)
        vb_desc.append((place(data), old['count'] + len(extra) // 16, 16, old['aoff'], 2, 0))
        wbi[slot] = len(vb_desc) - 1

    # the vertex region (stream entry 0) grows in 0x1000 steps; the shader and low-texture regions move up with it
    entries = [list(e) for e in R.entries]
    delta = max(0, align(pos, 0x1000) - entries[0][1])
    if delta:
        vd[entries[0][1]:entries[0][1]] = b'\0' * delta
        entries[0][1] += delta
        for e in entries[1:]:
            e[0] += delta
    for at, data in writes:
        vd[at:at + len(data)] = data
    hdr_end = 0x30 + 24 * len(R.vbs) + 12 * len(R.ibs)
    assert not any(vd[hdr_end:0x1000])
    vbo = align(hdr_end, 16)
    ibo = align(vbo + 24 * len(vb_desc), 16)
    assert ibo + 12 * len(ib_desc) <= 0x1000
    for i, t in enumerate(vb_desc):
        struct.pack_into('<6I', vd, vbo + 24 * i, *t)
    for i, t in enumerate(ib_desc):
        struct.pack_into('<IIHH', vd, ibo + 12 * i, *t)
    for o, v in ((0, vbo), (4, len(vb_desc)), (8, ibo), (12, len(ib_desc))):
        put32(vd, o, v)
    struct.pack_into('<6H', vd, 16, *wbi)

    def alloc(data, al=4):
        while len(w) % al:
            w.append(0)
        at = len(w)
        w.extend(data)
        return at

    m = R.models
    if len(exts) != len(R.ext):
        arr = bytearray()
        for name, bone, a, b in exts:
            arr += struct.pack('<IIII', alloc(name.encode() + b'\0', 1) - m, alloc(bone.encode() + b'\0', 1) - m, a, b)
        put32(w, m + 112, alloc(bytes(arr)) - m)
        put32(w, m + 116, len(exts))
    old = bytearray(w[m + u32(w, R.model_at):m + u32(w, R.model_at) + 64 * len(R.meshes)])
    for raw in new_meshes:
        old += struct.pack('<16I', *raw)
    put32(w, R.model_at, alloc(bytes(old)) - m)
    put32(w, R.model_at + 4, len(old) // 64)
    assert u32(w, m + 92) == len(R.ibs)   # the game sizes its per-index-buffer arrays by this word
    put32(w, m + 92, len(ib_desc))

    # the textures of other heads that the added materials use: each donor's small Mibl goes to the end of the low-resolution region, and the texture
    # tables of the streaming block (the low textures, the indices of the full-size ones, the chr/tex names with their sizes) get one entry each, so the
    # game streams the donor's full-size texture by its name (the files of chr/tex/nx are shared by all models). The block itself stays where it is
    # (the game takes its size from the distance to the next block, and its tail holds more structures); the three tables move to the end of the file
    sb = R.streaming
    hdr_len = R.xbc_pos - 0x10
    blk = bytearray(R.w[sb:sb + hdr_len])
    if add_tex:
        ti_c, ti_o, lt_p, ct_c, ct_o = u32(blk, 0x34), u32(blk, 0x38), u32(blk, 0x3c), u32(blk, 0x44), u32(blk, 0x48)
        ti = [struct.unpack_from('<H', blk, ti_o + 2 * i)[0] for i in range(ti_c)]
        chrs = [bytes(blk[ct_o + 20 * i:ct_o + 20 * i + 20]) for i in range(ct_c)]
        cnt, off, unk2, _ = [u32(blk, lt_p + 4 * i) for i in range(4)]
        lows = []
        for i in range(cnt):
            e = struct.unpack_from('<4I', blk, lt_p + off + 16 * i)
            lows.append([e[0], e[1], e[2], cstr(blk, lt_p + e[3])])
        low_start, low_size = entries[2][0], entries[2][1]
        assert len(vd) == low_start + low_size, 'the low-resolution textures are not at the end of the stream'
        for D, k in add_tex:
            dsb, dh = D.streaming, D.xbc_pos - 0x10
            dblk = bytes(D.w[dsb:dsb + dh])
            d_lt, d_ct_c, d_ct_o = u32(dblk, 0x3c), u32(dblk, 0x44), u32(dblk, 0x48)
            e = struct.unpack_from('<4I', dblk, d_lt + u32(dblk, d_lt + 4) + 16 * k)
            name = cstr(dblk, d_lt + e[3])
            slot_start = e[2] + D.entries[2][0]
            data = D.vd[slot_start:slot_start + e[1]]
            assert data[-4:] == b'LBIM', 'not a Mibl slot'
            lows.append([e[0], len(data), low_size, name])
            vd.extend(data)
            low_size += len(data)
            for j in range(d_ct_c):
                ch = dblk[d_ct_o + 20 * j:d_ct_o + 20 * j + 20]
                if u32(ch, 0) == int(name, 16):
                    chrs.append(bytes(ch))
                    ti.append(len(lows) - 1)
        entries[2][1] = low_size

        def alloc_tail(data):
            while len(w) % 4:
                w.append(0)
            at = len(w)
            w.extend(data)
            return at
        at_ti = alloc_tail(b''.join(struct.pack('<H', x) for x in ti))
        at_ct = alloc_tail(b''.join(chrs))
        strs = 0x10 + 16 * len(lows)
        lt = (struct.pack('<4I', len(lows), 0x10, unk2, strs)
              + b''.join(struct.pack('<4I', u, l, o, strs + 9 * i) for i, (u, l, o, n) in enumerate(lows))
              + b''.join(n.encode() + b'\0' for u, l, o, n in lows))
        at_lt = alloc_tail(lt)
        put32(blk, 0x34, len(ti)); put32(blk, 0x38, at_ti - sb)
        put32(blk, 0x3c, at_lt - sb)
        put32(blk, 0x44, len(chrs)); put32(blk, 0x48, at_ct - sb)

    # both copies of the streaming block (the wimdo's and the wismt header's) carry the stream and entry sizes
    comp = zlib.compress(bytes(vd), 9)
    xbc = b'xbc1' + struct.pack('<4I', 1, len(vd), len(comp), R.xbc_hash) + R.xbc_name + comp
    total = align(len(xbc), 16)

    def patch(buf, base):
        eo, so = u32(buf, base + 12), u32(buf, base + 20)
        for i, e in enumerate(entries):
            struct.pack_into('<2I', buf, base + eo + 20 * i, e[0], e[1])
        put32(buf, base + so, total)
        put32(buf, base + so + 4, len(vd))

    if add_tex:
        w[sb:sb + hdr_len] = blk
    patch(w, sb)
    s = bytearray(R.s[:R.xbc_pos]) + xbc + b'\0' * (total - len(xbc))
    s[0x10:0x10 + hdr_len] = w[sb:sb + hdr_len]
    return bytes(w), bytes(s)


# The heads whose own beard texture looks right on the borrowed shapes (looked at in the creator on every face, 2026-11-25): the beard texture is spread over
# the shape (spread_uv) and shows its stubble. On the others (fc121002, fc121003, fc131001) that spreading leaves speckles or nothing, because the opaque
# part of their beard texture is a thin strip; they, and face 0 (which has no beard material), use the flat point of their eyebrow texture.
TEXTURED = ('fc121001', 'fc131002', 'fc131003')


# The shared style lists, in the order the creator's grids show them (item n of the Mustache or Beard grid is style n; item 0 is "none").
# A style is the donor head's own draw of that kind.
UPPER = ('fc121003', 'fc131001', 'fc131002', 'fc131003')    # the mustaches of faces 3 to 6
LOWER = ('fc121001', 'fc121002', 'fc121003', 'fc131001', 'fc131002', 'fc131003', 'fc181060')   # the beards of faces 1 to 6, then the NPC goatee (the NPC full beard fc181030 is left out: its texture is only the thin edge of a beard whose body is painted into the face texture)
# the heads of the male faces 0 to 6
HEADS = ('fc111002', 'fc121001', 'fc121002', 'fc121003', 'fc131001', 'fc131002', 'fc131003')
BONE = {'U': 'JU_head', 'D': 'FC_jaw'}


def add_donor_materials(R, specs, host):
    """Gives recipient R one new material per spec, each a copy of its material number `host` (the eyebrow material, whose shader takes the hair
    colour) whose textures are the donor material's: specs are (donor head, donor material number). Returns (wimdo, {spec: new material number},
    add_tex), add_tex being the donor textures in the order of their new texture numbers (the recipient's own count, then one per entry)."""
    w = bytearray(R.w)
    mt = R.materials
    mo, mc = u32(w, mt), u32(w, mt + 4)
    nlow = u32(R.w, R.streaming + u32(R.w, R.streaming + 0x3c))
    mats = bytearray(w[mt + mo:mt + mo + 0x88 * mc])
    add_tex, tex_no, new_of = [], {}, {}
    for n, (D, dm) in enumerate(specs):
        dtex = material_texture_indexes(D, dm)
        flags = [struct.unpack_from('<HH', D.w, D.materials + u32(D.w, D.materials + u32(D.w, D.materials) + 0x88 * dm + 0x3c) + 4 * k)[1] for k in range(len(dtex))]
        while len(w) % 8:
            w.append(0)
        tex_at = len(w)
        for k, f in zip(dtex, flags):
            if (D.name, k) not in tex_no:
                tex_no[(D.name, k)] = nlow + len(add_tex)
                add_tex.append((D, k))
            w.extend(struct.pack('<HH', tex_no[(D.name, k)], f))
        mats += mats[0x88 * host:0x88 * (host + 1)]
        new = 0x88 * (mc + n)
        put32(mats, new + 0x3c, tex_at - mt)
        mats[new + 4:new + 8] = D.w[D.materials + u32(D.w, D.materials) + 0x88 * dm + 4:D.materials + u32(D.w, D.materials) + 0x88 * dm + 8]   # the donor's own render flags
        put32(mats, new + 0x40, len(dtex))
        new_of[(D.name, dm)] = mc + n
    while len(w) % 8:
        w.append(0)
    at = len(w)
    w.extend(mats)
    put32(w, mt, at - mt)
    put32(w, mt + 4, mc + len(specs))
    return bytes(w), new_of, add_tex


def host_material(head, which):
    """The material the added draws of `head` use: its own beard material (which also takes the hair colour) or its eyebrow material."""
    names = [n.lower() for n in head.material_names]
    pick = [i for i, n in enumerate(names) if 'hige' in n] if which == 'hige' else []
    pick = pick or [i for i, n in enumerate(names) if n.startswith('mayu')] or [i for i, n in enumerate(names) if 'hige' in n]   # face 6 has no eyebrow material
    if not pick:
        raise SystemExit('%s has neither a beard nor an eyebrow material' % head.name)
    return pick[0]


def build_head(R, donors, material_choice, extra_z, levels=0):
    """(wimdo, wismt, report) of head R with every style of UPPER and LOWER as components higeU<n> / higeD<n>."""
    parts, aliases = [], []
    native = {k: [(i, c) for i, c, _ in R.facial_hair() if c[4] == k] for k in 'UD'}
    if material_choice == 'auto':
        material_choice = 'hige' if R.name in TEXTURED else 'mayu'
    material = host_material(R, 'mayu' if material_choice == 'donor' else material_choice)
    # a draw of the same kind is shared between its styles' components: the draws of one donor are added once per style
    for kind, lst in (('U', UPPER), ('D', LOWER)):
        for n, name in enumerate(lst, 1):
            comp = ('hige%s%d' % (kind, n), BONE[kind], 1, 0)
            D = donors[name]
            draws = [i for i, c, _ in D.facial_hair() if c[4] == kind]
            if not draws:
                raise SystemExit('%s has no %s part' % (name, 'mustache' if kind == 'U' else 'beard'))
            for mesh in draws:
                if name == R.name:
                    aliases.append((mesh, [comp]))
                else:
                    comps = [comp]
                    # a head without a native draw of this kind gets the first style under the game's own name too, so the game's
                    # switch finds a component (faces 0 to 2 lack some)
                    if n == 1 and not native[kind]:
                        comps.append(('hige%sA' % kind, BONE[kind], 1, 0))
                    parts.append(dict(D=D, mesh=mesh, comps=comps, flat=True))
    if material_choice == 'donor':
        # every added draw wears its donor's own material and texture: the recipient gets one new material per donor material (a copy of its eyebrow
        # material with the donor's textures) and the donor's textures in its streaming tables
        specs = list(dict.fromkeys((P['D'], P['D'].meshes[P['mesh']][5]) for P in parts))
        w_in, new_of, add_tex = add_donor_materials(R, specs, material)
        for P in parts:
            P['material'] = new_of[(P['D'].name, P['D'].meshes[P['mesh']][5])]
        wimdo, wismt = transplant(R, parts, aliases, material, extra_z, levels, keep_uv=True, w_in=w_in, add_tex=add_tex)
        return wimdo, wismt, '%d added draws, %d aliases, %d added materials, %d added textures' % (len(parts), len(aliases), len(specs), len(add_tex))
    wimdo, wismt = transplant(R, parts, aliases, material, extra_z, levels, spread='hige' in R.material_names[material].lower() and material_choice == 'hige')
    return wimdo, wismt, '%d added draws, %d aliases, material %s' % (len(parts), len(aliases), R.material_names[material])


def fit_manifest(name, wimdo_path, wismt_path):
    """The lines the runtime's Modify window needs to move a style's vertices in memory (runtime/avatar_beard.c, the "fit").

    One line per numbered facial-hair mesh of the written head (higeU<n>, higeD<n>):
      mesh <head> <U|D><n> <vertex buffer offset in the vertex stream> <stride> <first used vertex> <last used vertex> <first vertex's bytes> <last vertex's bytes> <used vertices>
    where the used vertices are the ones the mesh's index buffer reaches, as ranges ("3-17,20,22-40"). The runtime finds the vertex stream in the guest's memory
    by the two vertices' bytes, then edits the positions (and the packed normals and tangents) of the used vertices.
    """
    H = Head(name, open(wimdo_path, 'rb').read(), open(wismt_path, 'rb').read())
    out = []
    for i, me in enumerate(H.meshes):
        if not me[0] & 0x100:
            continue
        ext = H.ext[(me[8] >> 16) & 0xff][0]
        if not (ext.startswith('hige') and ext[4] in 'UD' and ext[5:].isdigit()):
            continue
        vb, ib = H.vbs[me[2]], H.ibs[me[3]]
        idx = sorted(set(struct.unpack_from('<%dH' % ib['count'], H.vd, ib['off'])))
        assert vb['attrs'][0] == (0, 12) and vb['stride'] <= 48 and idx[-1] < vb['count']
        raw = lambda k: H.vd[vb['off'] + k * vb['stride']:vb['off'] + (k + 1) * vb['stride']].hex()
        runs, a = [], idx[0]
        for p, q in zip(idx, idx[1:] + [None]):
            if q != p + 1:
                runs.append(str(a) if a == p else '%d-%d' % (a, p))
                a = q
        out.append('mesh %s %s %d %d %d %d %s %s %s' % (name, ext[4:], vb['off'], vb['stride'], idx[0], idx[-1], raw(idx[0]), raw(idx[-1]), ','.join(runs)))
    return out


def main():
    global UPPER, LOWER
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--romfs', required=True, help='extracted RomFS folder (index.json, romfs.bin)')
    ap.add_argument('--out', required=True, help='mod folder to write (gets romfs/chr/fc/... and facial-hair-styles.txt)')
    ap.add_argument('--material', default='donor', choices=('donor', 'auto', 'hige', 'mayu'), help='material of the added draws: donor (default) = the donor draw\'s own material and texture, added to the head; auto = the beard material with its texture spread over the shape on the heads of TEXTURED and the flat point of the eyebrow material on the others; hige or mayu force one for every head')
    ap.add_argument('--extra-z', type=float, default=0.004, help='push every added vertex forward by this many metres (4 mm keeps the added shapes from sinking into the skin, which left holes in them)')
    ap.add_argument('--wrap', type=float, default=0.0012, help='lay every borrowed shape on the recipient\'s skin at the distance it lies from the donor\'s skin plus this many metres (0.0012 default); a negative value keeps the first way: shift every vertex along z by the difference of the two faces\' front depth plus --extra-z')
    ap.add_argument('--wrap-clear', type=float, default=0.0003, help='with --wrap: the least distance in metres from the skin that the middle of a triangle and of its edges keeps; vertices are lifted to keep it')
    ap.add_argument('--sink-under', action='store_true', help='with --wrap: sink the part of a shape that lies behind the chin on skin facing down into the skin (it removes a dark shelf behind the jaw but leaves a pale flat strip of bare chin underside, so it is off)')
    ap.add_argument('--smooth', type=float, default=1e-5, help='with --wrap: smoothing of the thin-plate field that carries a shape to another face (0 = the places of the single vertices as they are)')
    ap.add_argument('--smooth-fix', type=float, default=0.006, help='with --smooth: the most (metres) a vertex is moved along the skin\'s normal after the field to bring it to its distance from the skin')
    ap.add_argument('--no-stretch', action='store_true', help='move the beards as a whole by the difference of the lower lip heights instead of stretching them from the chin')
    ap.add_argument('--end-trim', type=float, default=0.004, help='cut this many metres off the rear end of every beard (each side behind the jaw)')
    ap.add_argument('--beard-shrink', type=float, default=0.98, help='multiply the height of a beard above the chin by this after the lip stretch (0.93: the top 4 mm lower)')
    ap.add_argument('--beard-drop', type=float, default=0.0, help='move the beards this many metres down on every face')
    ap.add_argument('--no-mouth', action='store_true', help='with --wrap: do not move a shape up or down by the difference of the two faces\' mouth heights (MOUTH)')
    ap.add_argument('--subdivide', type=int, default=2, help='cut the triangles of every borrowed shape into 4**n (the shape then follows the curve of the face instead of cutting through it); 0 keeps the donor\'s triangles')
    ap.add_argument('--heads', default=','.join(HEADS), help='the heads to write')
    ap.add_argument('--upper', type=int, default=len(UPPER), help='debug: only the first n mustaches')
    ap.add_argument('--lower', type=int, default=len(LOWER), help='debug: only the first n beards')
    args = ap.parse_args()
    UPPER, LOWER = UPPER[:args.upper], LOWER[:args.lower]
    global WRAP, WRAP_CLEAR, MOUTH_ON, CUT_UNDER, SMOOTH, BEARD_DROP, SMOOTH_FIX, BEARD_STRETCH, BEARD_SHRINK, END_TRIM
    BEARD_SHRINK = args.beard_shrink
    END_TRIM = args.end_trim
    BEARD_STRETCH = not args.no_stretch
    SMOOTH_FIX = args.smooth_fix
    SMOOTH = args.smooth
    BEARD_DROP = args.beard_drop
    CUT_UNDER = args.sink_under
    WRAP = args.wrap if args.wrap >= 0 else None
    WRAP_CLEAR = args.wrap_clear
    MOUTH_ON = not args.no_mouth
    arc = Archive(args.romfs)

    def load(name):
        return Head(name, arc.get('/chr/fc/%s.wimdo' % name), arc.get('/chr/fc/%s.wismt' % name))

    donors = {n: load(n) for n in dict.fromkeys(UPPER + LOWER + HEADS)}
    out = os.path.join(args.out, 'romfs', 'chr', 'fc')
    os.makedirs(out, exist_ok=True)
    for name in args.heads.split(','):
        wimdo, wismt, what = build_head(donors[name], donors, args.material, args.extra_z, args.subdivide)
        open(os.path.join(out, name + '.wimdo'), 'wb').write(wimdo)
        open(os.path.join(out, name + '.wismt'), 'wb').write(wismt)
        print('%s: %s, %d + %d bytes' % (name, what, len(wimdo), len(wismt)))
    with open(os.path.join(args.out, 'facial-hair-styles.txt'), 'w') as f:
        f.write('upper %d\nlower %d\n' % (len(UPPER), len(LOWER)))
        for name in args.heads.split(','):
            for line in fit_manifest(name, os.path.join(out, name + '.wimdo'), os.path.join(out, name + '.wismt')):
                f.write(line + '\n')
        for kind, lst in (('upper', UPPER), ('lower', LOWER)):
            for n, d in enumerate(lst, 1):
                f.write('# %s %d: %s\n' % (kind, n, d))


if __name__ == '__main__':
    sys.exit(main())
