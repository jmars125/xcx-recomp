"""A second implementation of runtime/gimk_merge.c and the JSON reader of runtime/bdat_merge.c
(bdat_gimk_records_json), written from docs/placement-files.md, for tests/gimk_merge_test.py to compare with.

combine(game, mods) -> (bytes or None, notes, why); mods: [(name, bytes)], highest priority first.
records(objs, ids, no_groups) -> edits; apply(base, edits) -> (bytes or None, why).
Also a command line like tests/bdat_merge_check.c's gimk command (python gimk_ref.py gimk GAME OUT name=file ...),
which prints the same "note ..." lines, to run on real files.
"""
import json
import os
import re
import struct
import sys

REC, LAB = 56, 52


def empty_esz(magic):
    """A label section with no entries: its entry size by its magic."""
    return 20 if magic in (b'GMNP', b'GMIP') else 152 if magic == b'GMEP' else 16


class Gimk:
    def __init__(self, b):
        self.b = b
        self.nrec, size = struct.unpack_from('<HI', b, 0x16)
        s2 = 0x10 + size
        self.s2 = s2
        self.nent, size2 = struct.unpack_from('<HI', b, s2 + 6)
        self.esz = (size2 - 16) // self.nent if self.nent else empty_esz(b[s2:s2 + 4])
        self.top, self.h1, self.h2 = b[:16], b[0x10:0x20], b[s2:s2 + 16]

    def rec(self, i):
        return self.b[0x20 + REC * i:0x20 + REC * (i + 1)]

    def label(self, i):
        return struct.unpack_from('<I', self.b, 0x20 + REC * i + LAB)[0]

    def ent(self, k):
        return self.b[self.s2 + 16 + self.esz * k:self.s2 + 16 + self.esz * (k + 1)]


def parse(b):
    if not b or len(b) < 0x30 or b[:4] != b'SPT ' or b[0x10:0x14] != b'GIMK':
        return None
    cnt, size = struct.unpack_from('<HI', b, 0x16)
    if size != 16 + REC * cnt or 0x10 + size + 16 > len(b):
        return None
    s2 = 0x10 + size
    n2, size2 = struct.unpack_from('<HI', b, s2 + 6)
    if s2 + size2 != len(b) or size2 < 16 or (n2 and (size2 - 16) % n2) or (not n2 and size2 != 16):
        return None
    g = Gimk(b)
    if any(g.label(i) >= n2 for i in range(cnt)):
        return None
    return g


def rec_eq(a, b):
    return a[:LAB] == b[:LAB] and a[LAB + 4:] == b[LAB + 4:]


def recs_of(g, k):
    return [g.rec(i) for i in range(g.nrec) if g.label(i) == k]


def group_eq(a, k, b, l):
    if a.ent(k) != b.ent(l):
        return False
    ra, rb = recs_of(a, k), recs_of(b, l)
    return len(ra) == len(rb) and all(rec_eq(x, y) for x, y in zip(ra, rb))


def changes(g, k, m):
    if g.ent(k) != m.ent(k):
        return True
    rg, rm = recs_of(g, k), recs_of(m, k)
    return len(rm) < len(rg) or not all(rec_eq(x, y) for x, y in zip(rg, rm))


def printable(c):
    return 0x20 <= c < 0x7f


def named(e, esz):
    if esz not in (16, 20) or not printable(e[0]):
        return False
    n = 0
    while n < 16 and printable(e[n]):
        n += 1
    return all(c == 0 for c in e[n:16])


def name_of(e, esz):
    n = 0
    while n < esz and n < 16 and printable(e[n]):
        n += 1
    if n < 2 or (n < 16 and n < esz and e[n]):
        return 'label'
    return 'label "%s"' % e[:n].decode()


def combine(game, mods):
    notes = []
    g = parse(game)
    if not g:
        return None, notes, "the game's file is not a placement file this reads"
    n = len(mods)
    if n > 256:
        return None, notes, 'more than 256 mods'
    m, used = [], []
    for name, data in mods:
        x = parse(data)
        ok = x is not None and x.esz == g.esz and x.nent >= g.nent and x.h1[:6] == g.h1[:6] and x.h2[:6] == g.h2[:6]
        if not ok:
            notes.append("left out: %s: its file is not the game's layout (or has fewer labels); not used" % name)
        m.append(x if ok else None)
        used.append(ok)
    if not any(used) or not used[0]:
        return None, notes, "the top mod's file is not the game's layout" if any(used) else "no mod's file can be used"
    names = [nm for nm, _ in mods]
    changed, lost, added, same, more = [0] * n, [0] * n, [0] * n, [0] * n, [0] * n
    owner = []
    for k in range(g.nent):
        o = -1
        for x in range(n):
            if not used[x] or not changes(g, k, m[x]):
                continue
            if o < 0:
                o = x
                changed[x] += 1
            else:
                lost[x] += 1
                notes.append('left out: %s: its changes to %s %d: %s changes it too' % (names[x], name_of(g.ent(k), g.esz),
                                                                                        k, names[o]))
        owner.append(o)
    ents = [m[owner[k]].ent(k) if owner[k] >= 0 else g.ent(k) for k in range(g.nent)]
    recs = []
    nxt = [0] * g.nent
    for i in range(g.nrec):
        k = g.label(i)
        if owner[k] < 0:
            recs.append(g.rec(i))
            continue
        w = m[owner[k]]
        while nxt[k] < w.nrec and w.label(nxt[k]) != k:
            nxt[k] += 1
        if nxt[k] == w.nrec:
            continue
        recs.append(w.rec(nxt[k]))
        nxt[k] += 1
    inplace = len(recs)
    for k in range(g.nent):
        if owner[k] < 0:
            continue
        w = m[owner[k]]
        recs += [w.rec(i) for i in range(nxt[k], w.nrec) if w.label(i) == k]
    for k in range(g.nent):
        ng = sum(1 for i in range(g.nrec) if g.label(i) == k)
        for x in range(n):
            if not used[x] or owner[k] == x:
                continue
            mine = recs_of(m[x], k)[ng:]
            recs += mine
            more[x] += len(mine)
    src = []
    for x in range(n):
        if not used[x]:
            continue
        for l in range(g.nent, m[x].nent):
            e = m[x].ent(l)
            dup = -1
            for q in range(g.nent, len(ents)):
                if ents[q] == e and (named(e, g.esz) or group_eq(m[src[q - g.nent][0]], src[q - g.nent][1], m[x], l)):
                    dup = q
                    break
            if dup >= 0:
                s = src[dup - g.nent][0]
                if group_eq(m[s], src[dup - g.nent][1], m[x], l):
                    same[x] += 1
                else:
                    lost[x] += 1
                    notes.append('left out: %s: its added %s: %s adds it too, with other records' %
                                 (names[x], name_of(e, g.esz), 'it' if s == x else names[s]))
                continue
            src.append((x, l))
            k = len(ents)
            ents.append(e)
            for r in recs_of(m[x], l):
                recs.append(r[:LAB] + struct.pack('<I', k) + r[LAB + 4:])
            added[x] += 1
    if len(recs) > 0xffff or len(ents) > 0xffff:
        return None, notes, 'more than 65535 records or labels'
    ids = [struct.unpack_from('<I', g.rec(i))[0] for i in range(g.nrec)]
    numbered = g.nrec > 0 and 0 not in ids and len(set(ids)) == len(ids)
    if numbered:
        top = max(max(ids), max(struct.unpack_from('<I', r)[0] for r in recs))
        renumbered = 0
        for i in range(inplace, len(recs)):
            v = struct.unpack_from('<I', recs[i])[0]
            if v == 0 or any(struct.unpack_from('<I', recs[j])[0] == v for j in range(i)):
                if top == 0xFFFFFFFF:
                    return None, notes, 'no instance id left for an added record'
                top += 1
                recs[i] = struct.pack('<I', top) + recs[i][4:]
                renumbered += 1
        if renumbered:
            notes.append('gimmick: %d added record(s) given instance ids of their own' % renumbered)
    for x in range(n):
        if used[x]:
            notes.append("gimmick: %s: %d label(s) changed, %d added, %d record(s) added to the game's labels, %d left out%s"
                         % (names[x], changed[x], added[x], more[x], lost[x],
                            ' (some added as another mod adds them)' if same[x] else ''))
    return write(g, recs, ents), notes, ''


def write(g, recs, ents):
    body, eb = b''.join(recs), b''.join(ents)
    h1 = g.h1[:6] + struct.pack('<HI', len(recs), 16 + len(body)) + g.h1[12:]
    h2 = g.h2[:6] + struct.pack('<HI', len(ents), 16 + len(eb)) + g.h2[12:]
    return g.top + h1 + body + h2 + eb


# ---- records and spawn groups as JSON

FIELDS = ['x', 'y', 'z', 'rx', 'ry', 'rz']


class Bad(Exception):
    pass


def whole(v, lo, hi):
    return isinstance(v, int) and not isinstance(v, bool) and lo <= v <= hi


FLT_MAX = 3.4028234663852886e38


def number(v):
    """A number a 32-bit float holds (not inf or NaN, not past the float's range); a whole number past 64 bits is not
    one (the C reader keeps no value for it)."""
    if isinstance(v, int) and not isinstance(v, bool):
        return -2 ** 63 <= v < 2 ** 63
    return isinstance(v, float) and -FLT_MAX <= v <= FLT_MAX


def f32(v):
    return struct.unpack('<f', struct.pack('<f', float(v)))[0]


def mm3(d):
    """The game's name hash: murmur3 (seed 0)."""
    h, m = 0, 0xFFFFFFFF
    for i in range(0, len(d) & ~3, 4):
        k = int.from_bytes(d[i:i + 4], 'little') * 0xCC9E2D51 & m
        h ^= (k << 15 | k >> 17) * 0x1B873593 & m
        h = ((h << 13 | h >> 19) & m) * 5 + 0xE6546B64 & m
    if len(d) & 3:
        k = int.from_bytes(d[len(d) & ~3:], 'little') * 0xCC9E2D51 & m
        h ^= (k << 15 | k >> 17) * 0x1B873593 & m
    h ^= len(d)
    h = (h ^ h >> 16) * 0x85EBCA6B & m
    h = (h ^ h >> 13) * 0xC2B2AE35 & m
    return h ^ h >> 16


LOCATIONS = 0xD12FB959   # the location table's name hash (FLD_Location)


def label_of(mod, name):
    """The label of the location mod names name (docs/mod-ids.md, "Labels of new locations"): "L_", then the 64-bit
    FNV-1a hash of "<mod>/<name>" as 13 base 32 digits (A-Z, 2-7), the highest first."""
    h = 0xCBF29CE484222325
    for b in ('%s/%s' % (mod, name)).encode('utf-8'):
        h = (h ^ b) * 0x100000001B3 & 0xFFFFFFFFFFFFFFFF
    return 'L_' + ''.join('ABCDEFGHIJKLMNOPQRSTUVWXYZ234567'[h >> 5 * i & 31] for i in range(12, -1, -1))


def rec_of(o, by_label, ids=None):
    known = {'x', 'y', 'z', 'rx', 'ry', 'rz', 'size', 'kind', 'type', 'like'}
    if by_label:
        known |= {'label', 'index', 'zone'}
    if not isinstance(o, dict) or set(o) - known:
        raise Bad('record')
    r = {'label': '', 'index': -1, 'group': -1, 'f': {}, 'kind': None, 'type': None, 'like': None, 'zone': None,
         'named': None}
    if by_label:
        lab = o.get('label')
        if isinstance(lab, str) and lab.startswith('@label:'):
            lab = r['named'] = (ids or {}).get(lab[1:])   # none for a name not declared or one whose key is taken
        if not isinstance(lab, str) or not 1 <= len(lab) <= 16 or any(not printable(ord(c)) for c in lab):
            raise Bad('label')
        r['label'] = lab
        if 'index' in o:
            if not whole(o['index'], 0, 0xFFFF):
                raise Bad('index')
            r['index'] = o['index']
        if 'zone' in o:
            if not whole(o['zone'], 0, 0xFFFFFFFF):
                raise Bad('zone')
            r['zone'] = o['zone']
    for i, f in enumerate(FIELDS):
        if f in o:
            if not number(o[f]):
                raise Bad(f)
            r['f'][i] = f32(o[f])
    if 'size' in o:
        s = o['size']
        s = [s] if number(s) else s if isinstance(s, list) and len(s) == 3 and all(number(v) for v in s) else None
        if s is None:
            raise Bad('size')
        for i, v in enumerate(s):
            r['f'][6 + i] = f32(v)
    if 'kind' in o:
        if not whole(o['kind'], 0, 0xFFFFFFFF):
            raise Bad('kind')
        r['kind'] = o['kind']
    if 'type' in o:
        if not whole(o['type'], 0, 0xFFFFFFFF):
            raise Bad('type')
        r['type'] = o['type']
    if 'like' in o:
        if not whole(o['like'], 0, 0xFFFF):
            raise Bad('like')
        r['like'] = o['like']
    return r


def group_count(b):
    """The spawn groups of an enemy spawn file ('GMEP'); -1 when b is not one."""
    g = parse(b)
    return g.nent if g and g.esz == 152 and g.h2[:4] == b'GMEP' else -1


def records(objs, ids=None, no_groups=False):
    """objs: the parsed JSON files of one mod, in order. ids: {"row:<name>": number, "label:<name>": label} for
    "@row:<name>" and "@label:<name>". no_groups: the copy they go on has no spawn groups, so a group may leave out
    "like"."""
    e = {'rec': [], 'grp': []}
    for o in objs:
        if not isinstance(o, dict) or set(o) - {'records', 'groups'}:
            raise Bad('file')
        rs, gs = o.get('records', []), o.get('groups', [])
        if not isinstance(rs, list) or not isinstance(gs, list) or not rs + gs:
            raise Bad('lists')
        for x in rs:
            e['rec'].append(rec_of(x, True, ids))
        for x in gs:
            if not isinstance(x, dict) or set(x) - {'name', 'like', 'enemies', 'count', 'level', 'words', 'points'}:
                raise Bad('group')
            if 'like' not in x and not no_groups:
                raise Bad('no "like"')
            if 'like' in x and not whole(x['like'], 0, 0xFFFF):
                raise Bad('like')
            gr = {'like': x.get('like'), 'nen': 0, 'word': {}}
            if 'enemies' in x:
                en = x['enemies']
                if not isinstance(en, list) or not 1 <= len(en) <= 3:
                    raise Bad('enemies')
                for i, p in enumerate(en):
                    if not isinstance(p, list) or len(p) != 2 or not whole(p[1], 0, 0xFFFFFFFF):
                        raise Bad('pair')
                    row = p[0]
                    if isinstance(row, str) and row.startswith('@row:'):
                        row = (ids or {}).get(row[1:])
                    if not whole(row, 0, 0xFFFFFFFF):
                        raise Bad('row')
                    gr['word'][2 * i], gr['word'][2 * i + 1] = row, p[1]
                gr['nen'] = len(en)
            if 'count' in x:
                if not whole(x['count'], 1, 0xFFFF):
                    raise Bad('count')
                gr['word'][6] = x['count']
            if 'level' in x:
                lv = x['level']
                if not isinstance(lv, list) or len(lv) != 2 or not whole(lv[0], 0, 0xFFFF) or not whole(lv[1], lv[0], 0xFFFF):
                    raise Bad('level')
                gr['word'][12], gr['word'][13] = lv
            for w, v in x.get('words', {}).items():
                if not (1 <= len(w) <= 2 and w.isdigit() and int(w) < 38 and whole(v, 0, 0xFFFFFFFF)):
                    raise Bad('words')
                gr['word'][int(w)] = v
            pts = x.get('points')
            if not isinstance(pts, list) or not pts:
                raise Bad('points')
            for p in pts:
                r = rec_of(p, False)
                if not all(i in r['f'] for i in range(3)):
                    raise Bad('xyz')
                r['group'] = len(e['grp'])
                e['rec'].append(r)
            e['grp'].append(gr)
    return e


def put_fields(rec, r):
    rec = bytearray(rec)
    for i, v in r['f'].items():
        struct.pack_into('<f', rec, 8 + 4 * i, v)
    if r['type'] is not None:
        struct.pack_into('<I', rec, 44, r['type'])
    if r['kind'] is not None:
        struct.pack_into('<I', rec, 48, r['kind'])
    return bytes(rec)


def complete(r):
    """All a record with nothing to copy needs: x, y, z, the three sizes, kind and type."""
    return all(i in r['f'] for i in (0, 1, 2, 6, 7, 8)) and r['kind'] is not None and r['type'] is not None


def new_rec(t, k, r):
    return put_fields(bytes(8) + t[8:LAB] + struct.pack('<I', k) + t[LAB + 4:], r)


def apply(base, e, zone=0):
    g = parse(base)
    if not g:
        return None, 'unreadable'
    names = g.esz in (16, 20)
    groups = g.esz == 152 and g.h2[:4] == b'GMEP'
    if any(r['group'] < 0 for r in e['rec']) and not names:
        return None, 'not names'
    if e['grp'] and not groups:
        return None, 'groups'
    if g.nrec + len(e['rec']) > 0xFFFF or g.nent + len(e['rec']) + len(e['grp']) > 0xFFFF:
        return None, 'more than 65535 records or labels'
    recs = [g.rec(i) for i in range(g.nrec)]
    ents = [g.ent(k) for k in range(g.nent)]
    made = set()
    gk = []
    for gr in e['grp']:
        if gr['like'] is None:
            if g.nent:
                return None, 'no like'
            if not gr['nen'] or 6 not in gr['word']:
                return None, 'enemies and count'
            q = bytearray(g.esz)
        elif gr['like'] >= g.nent:
            return None, 'like'
        else:
            q = bytearray(ents[gr['like']])
        if gr['nen']:
            q[:24] = bytes(24)
        for w, v in gr['word'].items():
            struct.pack_into('<I', q, 4 * w, v)
        gk.append(len(ents))
        made.add(len(ents))
        ents.append(bytes(q))
    for r in e['rec']:
        if r['like'] is not None and r['like'] >= g.nrec:
            return None, 'like'
        if r['group'] >= 0:
            gr = e['grp'][r['group']]
            t = g.rec(r['like']) if r['like'] is not None else next(
                (g.rec(i) for i in range(g.nrec) if g.label(i) == gr['like']), None)
            if t is None and (gr['like'] is None or not g.nrec):
                if not complete(r):
                    return None, 'needs'
                t = bytes(REC)
            if t is None:
                return None, 'no point'
            recs.append(new_rec(t, gk[r['group']], r))
            continue
        want = r['label'].encode().ljust(16, b'\0')
        k = next((k for k in range(len(ents)) if ents[k][:16] == want), -1)
        if r['named'] and (g.h2[:4] != b'GMLD' or any(mm3(e[:16].rstrip(b'\0')) == mm3(want.rstrip(b'\0'))
                                                         for e in ents[:g.nent])):
            return None, 'a location label elsewhere, or one the file has'
        if r['zone'] is not None:
            if g.esz != 20 or (k >= 0 and k not in made):
                return None, 'zone'
            if k >= 0 and struct.unpack_from('<I', ents[k], 16)[0] != r['zone']:
                return None, 'zone differs'
        if k >= 0 and k not in made:
            hit, seen = False, 0
            for q in range(len(recs)):
                if struct.unpack_from('<I', recs[q], LAB)[0] != k:
                    continue
                if r['index'] < 0 or r['index'] == seen:
                    recs[q] = put_fields(recs[q], r)
                    hit = True
                seen += 1
            if not hit:
                return None, 'index'
            continue
        if not g.nrec and not complete(r):
            return None, 'needs'
        if not all(i in r['f'] for i in range(3)):
            return None, 'xyz'
        if k < 0:
            k = len(ents)
            if g.nent:
                ents.append(want + ents[g.nent - 1][16:])
            else:
                ents.append(want + (struct.pack('<I', zone) if g.esz == 20 else bytes(g.esz - 16)))
            if r['zone'] is not None:
                ents[k] = want + struct.pack('<I', r['zone'])
            made.add(k)
        t = g.rec(r['like'] if r['like'] is not None else g.nrec - 1) if g.nrec else bytes(REC)
        recs.append(new_rec(t, k, r))
    if len(recs) > 0xFFFF or len(ents) > 0xFFFF:
        return None, 'too many'
    return write(g, recs, ents), ''


def main(argv):
    """gimk GAME OUT [--ids=FILE] [--zone=N] name=file.gimk|name=records.json ...: as bdat_merge_check's gimk
    command."""
    if len(argv) < 5 or argv[1] != 'gimk':
        print(main.__doc__)
        return 1
    game = open(argv[2], 'rb').read()
    order, whole_copy, objs, ids, zone = [], {}, {}, {}, 0
    for a in argv[4:]:
        if a.startswith('--zone='):   # a decimal number as a folder name has it, else refused
            if not re.fullmatch('[0-9]+', a[7:]) or int(a[7:]) > 0xFFFFFFFF:
                print('bad --zone: ' + a[7:])
                return 1
            zone = int(a[7:])
            continue
        if a.startswith('--ids='):
            for mod, entries in json.load(open(a[6:], encoding='utf-8')).items():
                ids[mod] = {'%s:%s' % (x['kind'], x['name']): x['number'] for x in entries}
                ids[mod].update({'label:' + x['name']: label_of(mod, x['name']) for x in entries if x['kind'] == 'row' and
                                 x['table'] in ('FLD_Location', '<%08X>' % LOCATIONS) and not x.get('label_taken')})
            continue
        name, path = a.split('=', 1)
        if name not in order:
            order.append(name)
        if path.endswith('.json'):
            objs.setdefault(name, []).append((os.path.basename(path), json.load(open(path, encoding='utf-8'))))
        else:
            whole_copy[name] = open(path, 'rb').read()
    mods, notes, edits = [], [], {}
    for name in order:   # every mod's JSON files read first, as the serve does; a file that can't be used left out
        e = edits[name] = {'rec': [], 'grp': []}
        no_groups = group_count(whole_copy.get(name, game)) <= 0
        for fname, obj in objs.get(name, []):
            try:
                one = records([obj], ids.get(name), no_groups)
            except Bad as ex:
                notes.append('left out: %s: its %s: %s' % (name, fname, ex))
                continue
            for r in one['rec']:
                if r['group'] >= 0:
                    r['group'] += len(e['grp'])
            e['rec'] += one['rec']
            e['grp'] += one['grp']
    for name in order:   # then each mod's records put on its copy
        data, e = whole_copy.get(name), edits[name]
        if e['rec'] or e['grp']:
            made, why = apply(data if data is not None else game, e, zone)
            if made is None:   # its records left out, its whole copy kept
                notes.append('left out: %s: its records: %s' % (name, why))
            else:
                data = made
        if data is not None:
            mods.append((name, data))
    if not mods:
        out, more, why = None, [], "no mod's file or records can be used"
    else:
        out, more, why = combine(game, mods)
    for line in notes + more:
        print('note ' + line)
    if out is None:
        print('unmergeable ' + why)
        return 2
    open(argv[3], 'wb').write(out)
    return 0


if __name__ == '__main__':
    sys.exit(main(sys.argv))
