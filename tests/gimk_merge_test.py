"""A zone's placement files combined and mods' records put on them (runtime/gimk_merge.c, the JSON reader in
runtime/bdat_merge.c; docs/placement-files.md), on made-up files: no game files needed.

Each case runs through tests/bdat_merge_check.c's gimk command (built with clang as tests/bdat_merge_test.py finds
it) and through tests/gimk_ref.py, a second implementation of the same rules, and the two must agree byte for byte
and line for line; the cases then check the result against the rules. Random cases at the end compare the two on
mods made by random edits.

    python tests/gimk_merge_test.py      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>;
                                          XCX_REQUIRE_CLANG=1, as on CI, makes a missing one a failure)
"""
import json
import os
import random
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
REF = ROOT / 'tests' / 'gimk_ref.py'
sys.path.insert(0, str(ROOT / 'tests'))
from gimk_ref import label_of   # noqa: E402


def clang():
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


def gimk(recs, labels, esz=16, magic=b'GMLD'):
    """A placement file: recs = [(script or instance id, x, label index)] or full (id, x, label, y, z, sizes, kind)
    tuples; labels = [entry bytes], padded to esz."""
    body = b''
    for r in recs:
        i, x, lab = r[:3]
        y, z, sz, kind = (r[3:] + (0.0, 0.0, (1.0, 2.0, 3.0), 2)[len(r) - 3:])[:4]
        body += struct.pack('<II3f3f3fII', i, 0x11, x, y, z, 0.0, 0.5, 0.0, *sz, 4, kind) + struct.pack('<I', lab)
    ents = b''.join(e.ljust(esz, b'\0')[:esz] for e in labels)
    return (b'SPT ' + struct.pack('<III', 1, 2, 0) + b'GIMK' + struct.pack('<HHII', 1, len(recs), 16 + len(body), 0) +
            body + magic + struct.pack('<HHII', 1, len(labels), 16 + len(ents), 0) + ents)


def read(b):
    """(records as (id, +4, x, y, z, sizes, kind, label), labels as bytes)."""
    n, size = struct.unpack_from('<HI', b, 0x16)
    recs = []
    for i in range(n):
        v = struct.unpack_from('<II9fIII', b, 0x20 + 56 * i)
        recs.append((v[0], v[1], round(v[2], 3), round(v[3], 3), round(v[4], 3), tuple(round(s, 3) for s in v[8:11]),
                     v[12], v[13]))
    s2 = 0x10 + size
    m, size2 = struct.unpack_from('<HI', b, s2 + 6)
    es = (size2 - 16) // m if m else 0
    assert s2 + size2 == len(b)
    return recs, [b[s2 + 16 + es * k:s2 + 16 + es * (k + 1)] for k in range(m)]


def raw(b, i):
    """Record i of a placement file as its 56 bytes."""
    return b[0x20 + 56 * i:0x20 + 56 * (i + 1)]


def group(enemy=7, rate=100, level=(5, 6), count=1):
    """A spawn group entry (152 bytes): an enemy pair, the count at word 6, levels at 12/13, a distance at 16."""
    w = [0] * 38
    w[0], w[1], w[6], w[12], w[13], w[16] = enemy, rate, count, level[0], level[1], 0x447A0000
    return struct.pack('<38I', *w)


def cut(line):
    """A note with the reason a mod's records were left out cut off: C and the reference word their reasons each
    their own way."""
    m = re.match(r'(left out: .+?: its [^:]+):', line)
    return m.group(1) if m else line


NPC = dict(esz=20, magic=b'GMNP')
SPAWN = dict(esz=152, magic=b'GMEP')


def npc_label(name, zone=1501):
    return name.ljust(16, b'\0') + struct.pack('<I', zone)


class Clang(unittest.TestCase):
    def test_clang_is_there_when_required(self):
        if os.environ.get('XCX_REQUIRE_CLANG') and not clang():   # CI: a skip would be a pass that tested nothing
            self.fail('no clang (XCX_CLANG or MSYS2 UCRT64), and XCX_REQUIRE_CLANG is set')


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class GimkMerge(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = Path(cls.tmp.name)
        exe = cls.dir / ('bdat_merge_check' + ('.exe' if os.name == 'nt' else ''))
        rt = ROOT / 'runtime'
        subprocess.run([clang(), '-O1', '-Wall', '-Werror', f'-I{rt}', str(ROOT / 'tests/bdat_merge_check.c'),
                        str(rt / 'bdat_merge.c'), str(rt / 'gimk_merge.c'), '-o', str(exe)], check=True)
        cls.c = [str(exe)]
        cls.py = [sys.executable, '-I', str(REF)]

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_both(self, game, mods, ids=None, code=0, zone=None):
        """mods: [(name, bytes | dict | [dict, ...])]: a whole copy, or JSON files of records (put on the game's copy,
        or on the mod's whole copy when the same name also gives one); zone: --zone=N. Returns (records, labels) and
        the notes; the file itself is left in self.last."""
        d = Path(tempfile.mkdtemp(dir=self.dir))
        (d / 'game.gimk').write_bytes(game)
        args = [] if zone is None else ['--zone=%d' % zone]
        if ids:
            (d / 'ids.json').write_text(json.dumps(ids))
            args.append('--ids=' + str(d / 'ids.json'))
        for k, (nm, data) in enumerate(mods):
            for j, part in enumerate(data if isinstance(data, list) else [data]):
                if isinstance(part, (dict, str)):   # a str: JSON text as written (1e999 has no json.dumps form)
                    p = d / ('%s_%d_%d.json' % (nm, k, j))
                    p.write_text(part if isinstance(part, str) else json.dumps(part))
                else:
                    p = d / ('%s_%d_%d.gimk' % (nm, k, j))
                    p.write_bytes(part)
                args.append(nm + '=' + str(p))
        got = {}
        for side, cmd in (('c', self.c), ('py', self.py)):
            out = d / ('out_%s.gimk' % side)
            r = subprocess.run(cmd + ['gimk', str(d / 'game.gimk'), str(out)] + args, capture_output=True, text=True)
            notes = [cut(ln[5:]) for ln in r.stdout.splitlines() if ln.startswith('note ')]
            got[side] = (r.returncode, out.read_bytes() if r.returncode == 0 else None, notes, r.stdout)
        self.assertEqual(got['c'][0], code, got['c'][3])
        self.assertEqual(got['py'][0], code, 'reference: ' + got['py'][3])
        self.assertEqual(got['c'][1], got['py'][1], 'C and reference files differ')
        self.assertEqual(got['c'][2], got['py'][2], 'C and reference lines differ')
        self.last = got['c'][1]
        return (read(got['c'][1]) if code == 0 else None), got['c'][3]

    # ---- whole copies combined label by label

    def test_two_mods_combine_label_by_label(self):
        labs = [b'LOC_A', b'LOC_B', b'CAMP_07']
        game = gimk([(0, 1.0, 0), (0, 2.0, 1), (0, 3.0, 2), (0, 3.5, 2)], labs)
        # a: moves LOC_A, adds SITE_A (two boxes); b: moves LOC_A too (left out), removes CAMP_07's boxes, adds SITE_B
        a = gimk([(0, 10.0, 0), (0, 2.0, 1), (0, 3.0, 2), (0, 3.5, 2), (0, 50.0, 3), (0, 51.0, 3)], labs + [b'SITE_A'])
        b = gimk([(0, 11.0, 0), (0, 2.0, 1), (0, 60.0, 3)], labs + [b'SITE_B'])
        (recs, labels), out = self.run_both(game, [('a', a), ('b', b)])
        self.assertEqual([lab.rstrip(b'\0') for lab in labels], labs + [b'SITE_A', b'SITE_B'])
        self.assertEqual([(r[2], r[7]) for r in recs], [(10.0, 0), (2.0, 1), (50.0, 3), (51.0, 3), (60.0, 4)])
        self.assertIn('left out: b: its changes to label "LOC_A" 0: a changes it too', out)
        self.assertIn("gimmick: a: 1 label(s) changed, 1 added, 0 record(s) added to the game's labels, 0 left out", out)
        self.assertIn("gimmick: b: 1 label(s) changed, 1 added, 0 record(s) added to the game's labels, 1 left out", out)

    def test_256_mods_combine(self):
        game = gimk([(0, 1.0, 0)], [b'LOC_A'])
        mods = [('m%03d' % k, gimk([(0, 1.0, 0), (0, 100.0 + k, 1)], [b'LOC_A', b'SITE_%03d' % k])) for k in range(256)]
        (recs, labels), _ = self.run_both(game, mods)
        self.assertEqual([lab.rstrip(b'\0') for lab in labels], [b'LOC_A'] + [b'SITE_%03d' % k for k in range(256)])
        self.assertEqual([r[2] for r in recs], [1.0] + [100.0 + k for k in range(256)])

    def test_added_records_get_instance_ids_of_their_own(self):
        labs = [b'Se_1501_02', b'Se_FN_01']
        game = gimk([(100001, 1.0, 0), (100002, 2.0, 1)], labs)
        a = gimk([(100001, 1.0, 0), (100002, 2.0, 1), (100003, 70.0, 1)], labs)   # each adds an FN sound
        b = gimk([(100001, 1.0, 0), (100002, 2.0, 1), (100003, 80.0, 1)], labs)   # with the same next id
        (recs, _), out = self.run_both(game, [('a', a), ('b', b)])
        self.assertEqual([(r[0], r[2], r[7]) for r in recs],
                         [(100001, 1.0, 0), (100002, 2.0, 1), (100003, 70.0, 1), (100004, 80.0, 1)])
        self.assertNotIn('left out:', out)
        # a mod that moves the game's record under that label owns it; a lower one's edit there is left out, the
        # records it adds there kept
        c = gimk([(100001, 1.0, 0), (100002, 9.0, 1)], labs)
        d = gimk([(100001, 1.0, 0), (100002, 7.0, 1), (100003, 90.0, 1)], labs)
        (recs, _), out = self.run_both(game, [('c', c), ('d', d)])
        self.assertEqual([(r[0], r[2]) for r in recs], [(100001, 1.0), (100002, 9.0), (100003, 90.0)])
        self.assertIn('left out: d: its changes to label "Se_FN_01" 1: c changes it too', out)

    def test_the_top_mods_file_not_the_games_layout_is_not_combined(self):
        labs = [b'A1', b'B1']
        game = gimk([(0, 1.0, 0), (0, 2.0, 1)], labs)
        _, out = self.run_both(game, [('bad', gimk([(0, 1.0, 0)], labs[:1])), ('d', game)], code=2)
        self.assertIn("the top mod's file is not the game's layout", out)

    def test_the_same_label_added_alike_is_one_copy(self):
        game = gimk([(0, 1.0, 0)], [b'LOC_A'])
        a = gimk([(0, 1.0, 0), (0, 5.0, 1)], [b'LOC_A', b'SHARED'])
        c = gimk([(0, 1.0, 0), (0, 6.0, 1)], [b'LOC_A', b'SHARED'])
        (recs, labels), out = self.run_both(game, [('a', a), ('b', a), ('c', c)])
        self.assertEqual(len(labels), 2)
        self.assertEqual([r[2] for r in recs], [1.0, 5.0])
        self.assertIn('left out: c: its added label "SHARED": a adds it too, with other records', out)
        self.assertNotIn('left out: b', out)

    def test_twenty_byte_labels_are_names_too(self):
        # the NPC and collection point files: a 16-byte name, then the zone; two mods adding one name: one kept
        labs = [npc_label(b'uni0124_00'), npc_label(b'uni0142_00')]
        game = gimk([(0, 1.0, 0), (0, 2.0, 1)], labs, **NPC)
        a = gimk([(0, 1.0, 0), (0, 2.0, 1), (0, 5.0, 2)], labs + [npc_label(b'modnpc_01')], **NPC)
        b = gimk([(0, 1.0, 0), (0, 2.0, 1), (0, 6.0, 2)], labs + [npc_label(b'modnpc_01')], **NPC)
        (recs, labels), out = self.run_both(game, [('a', a), ('b', b)])
        self.assertEqual(labels, labs + [npc_label(b'modnpc_01')])
        self.assertEqual([r[2] for r in recs], [1.0, 2.0, 5.0])
        self.assertIn('left out: b: its added label "modnpc_01": a adds it too, with other records', out)

    def test_spawn_groups_alike_but_with_other_points_are_both_kept(self):
        game = gimk([(0, 1.0, 0)], [group()], **SPAWN)
        a = gimk([(0, 1.0, 0), (0, 5.0, 1)], [group(), group(9)], **SPAWN)
        c = gimk([(0, 1.0, 0), (0, 6.0, 1)], [group(), group(9)], **SPAWN)
        (recs, labels), out = self.run_both(game, [('a', a), ('c', c)])
        self.assertEqual([(r[2], r[7]) for r in recs], [(1.0, 0), (5.0, 1), (6.0, 2)])
        self.assertNotIn('left out:', out)

    # ---- records by label as JSON

    def test_records_by_label_from_two_mods_combine(self):
        labs = [b'', b'LI_A001', b'LI_A002']
        game = gimk([(0, 1.0, 1), (0, 2.0, 2)], labs)
        a = {'records': [{'label': 'LI_A002', 'size': 4.0},                       # a game point: only its size
                         {'label': 'moda_pt1', 'x': 50.0, 'y': 2.0, 'z': 3.0, 'kind': 1, 'size': [5, 0.1, 0]}]}
        b = {'records': [{'label': 'modb_pt1', 'x': 60.0, 'y': 4.0, 'z': 5.0},
                         {'label': 'modb_pt1', 'x': 61.0, 'y': 4.0, 'z': 5.0}]}   # a second record under it
        (recs, labels), out = self.run_both(game, [('a', a), ('b', b)])
        self.assertEqual([lab.rstrip(b'\0') for lab in labels], labs + [b'moda_pt1', b'modb_pt1'])
        self.assertEqual([(r[2], r[7]) for r in recs], [(1.0, 1), (2.0, 2), (50.0, 3), (60.0, 4), (61.0, 4)])
        self.assertNotIn('left out:', out)
        self.assertEqual(recs[1][5], (4.0, 2.0, 3.0))                 # LI_A002: the first size only
        self.assertEqual(recs[2][2:7], (50.0, 2.0, 3.0, (5.0, 0.1, 0.0), 1))
        # a new record is a copy of the file's last one, its script id and the word after it cleared
        self.assertEqual(recs[3][:2], (0, 0))
        self.assertEqual(recs[3][5], (1.0, 2.0, 3.0))
        # the same new label from two mods with other records: the higher one's, and a line
        c = {'records': [{'label': 'moda_pt1', 'x': 70.0, 'y': 2.0, 'z': 3.0}]}
        _, out = self.run_both(game, [('a', a), ('c', c)])
        self.assertIn('left out: c: its added label "moda_pt1": a adds it too, with other records', out)

    def test_records_on_the_mods_whole_copy_and_like(self):
        labs = [b'LOC_A', b'LOC_B']
        game = gimk([(0, 1.0, 0, 0.0, 0.0, (1.0, 1.0, 1.0), 1), (0, 2.0, 1, 0.0, 0.0, (9.0, 9.0, 9.0), 2)], labs)
        whole = gimk([(0, 1.0, 0, 0.0, 0.0, (1.0, 1.0, 1.0), 1), (0, 2.0, 1, 0.0, 0.0, (9.0, 9.0, 9.0), 2),
                      (0, 3.0, 2, 0.0, 0.0, (3.0, 3.0, 3.0), 1)], labs + [b'MINE'])
        recs_json = {'records': [{'label': 'MINE', 'y': 7.0}, {'label': 'NEXT', 'x': 4, 'y': 0, 'z': 0, 'like': 0}]}
        (recs, labels), _ = self.run_both(game, [('a', [whole, recs_json])])
        self.assertEqual([lab.rstrip(b'\0') for lab in labels], labs + [b'MINE', b'NEXT'])
        self.assertEqual(recs[2][3], 7.0)                              # on the mod's copy: its own label's record
        self.assertEqual((recs[3][5], recs[3][6]), ((1.0, 1.0, 1.0), 1))   # like 0: record 0's sizes and kind

    def test_npc_records_keep_the_zone_word(self):
        labs = [npc_label(b'uni0124_00'), npc_label(b'uni0142_00')]
        game = gimk([(0, 1.0, 0), (0, 2.0, 1)], labs, **NPC)
        a = {'records': [{'label': 'uni0142_00', 'x': -900.5}, {'label': 'glacier_npc01', 'x': 1, 'y': 2, 'z': 3}]}
        (recs, labels), _ = self.run_both(game, [('a', a)])
        self.assertEqual(labels[2], npc_label(b'glacier_npc01'))
        self.assertEqual([r[2] for r in recs], [1.0, -900.5, 1.0])

    def test_records_that_cant_be_put_on_say_why(self):
        # alone, a mod whose records are left out leaves nothing to combine (the game reads its own copy)
        game = gimk([(0, 1.0, 1)], [b'', b'LI_A001'])
        for recs, why in (({'records': [{'label': 'new_pt', 'x': 1.0}]}, 'a new one needs x, y and z'),
                          ({'records': [{'label': 'LI_A001', 'index': 3, 'size': 1.0}]}, 'has no record 3'),
                          ({'records': [{'label': 'LI_A001', 'colour': 1}]}, 'unknown key "colour"'),
                          ({'records': [{'label': 'LI_A001', 'like': 9, 'x': 1, 'y': 1, 'z': 1}]}, '"like" 9 is past'),
                          ({'records': [{'label': 'LI_A001', 'size': [1, 2]}]}, '"size" is not a number or a list'),
                          ({'rows': []}, 'unknown key "rows"'),
                          ({'records': []}, 'no "records" or "groups" list'),
                          ({'records': [{'label': 'LI_A001', 'x': 1e39}]}, '"x" is not a number a float holds'),
                          ('{"records": [{"label": "LI_A001", "y": 20000000000000000000}]}', '"y" is not a number'),
                          ('{"records": [{"label": "LI_A001", "size": [1, 1e999, 1]}]}', '"size" is not a number'),
                          ({'groups': [{'like': 0, 'points': [{'x': 1, 'y': 1, 'z': 1}]}]},
                           '"groups" are for the enemy spawn file only')):
            _, out = self.run_both(game, [('a', recs)], code=2)
            self.assertIn(why, out)

    # ---- spawn groups as JSON

    def spawn_game(self):
        # script ids as the game's spawn files have them: most points none (so not a numbered file)
        return gimk([(1, 1.0, 0, 0.0, 0.0, (5.0, 0.01, 1.0), 2), (0, 2.0, 1, 0.0, 0.0, (3.0, 1.0, 3.0), 2),
                     (3, 2.5, 1)], [group(7), group(8, level=(10, 12), count=2)], **SPAWN)

    def test_a_spawn_group_is_added_with_its_points(self):
        g = {'groups': [{'name': 'shelf', 'like': 1, 'enemies': [[2051, 100], [2052, 50]], 'count': 3,
                         'level': [60, 62], 'words': {'7': 2},
                         'points': [{'x': 10, 'y': 1, 'z': 2, 'ry': 1.5}, {'x': 11, 'y': 1, 'z': 2, 'size': [8, 1, 8]}]}]}
        (recs, labels), _ = self.run_both(self.spawn_game(), [('a', g)])
        self.assertEqual(len(labels), 3)
        w = struct.unpack('<38I', labels[2])
        self.assertEqual(w[:8], (2051, 100, 2052, 50, 0, 0, 3, 2))
        self.assertEqual((w[12], w[13], w[16]), (60, 62, 0x447A0000))   # the like group's other words kept
        self.assertEqual([(r[0], r[1], r[2], r[7]) for r in recs[3:]], [(0, 0, 10.0, 2), (0, 0, 11.0, 2)])
        self.assertEqual(recs[3][5], (3.0, 1.0, 3.0))                   # group 1's first point's sizes
        self.assertEqual(recs[4][5], (8.0, 1.0, 8.0))

    def test_two_mods_spawn_groups_are_all_kept(self):
        a = {'groups': [{'like': 0, 'enemies': [[100, 100]], 'points': [{'x': 20, 'y': 0, 'z': 0}]}]}
        b = {'groups': [{'like': 0, 'enemies': [[200, 100]], 'points': [{'x': 30, 'y': 0, 'z': 0}]},
                        {'like': 1, 'level': [90, 92], 'points': [{'x': 31, 'y': 0, 'z': 0}]}]}
        (recs, labels), out = self.run_both(self.spawn_game(), [('a', a), ('b', b)])
        self.assertEqual([struct.unpack_from('<I', e)[0] for e in labels], [7, 8, 100, 200, 8])
        self.assertEqual([(r[2], r[7]) for r in recs[3:]], [(20.0, 2), (30.0, 3), (31.0, 4)])
        self.assertNotIn('left out:', out)
        self.assertIn("gimmick: b: 0 label(s) changed, 2 added", out)
        # the same group from both: one copy
        _, out = self.run_both(self.spawn_game(), [('a', a), ('c', a)])
        self.assertIn('(some added as another mod adds them)', out)

    def test_added_records_get_new_ids_in_their_order(self):
        # a numbered file (every id its own, none 0): added records whose ids are taken get the next free ids, in the
        # records' order, not their ids' order
        labs = [b'S0', b'S1']
        game = gimk([(10, 1.0, 0), (20, 2.0, 1)], labs)
        a = gimk([(10, 1.0, 0), (20, 2.0, 1), (20, 5.0, 2), (0, 6.0, 2), (10, 7.0, 2), (30, 8.0, 2)], labs + [b'NEW'])
        (recs, labels), out = self.run_both(game, [('a', a)])
        self.assertEqual([(r[0], r[2]) for r in recs], [(10, 1.0), (20, 2.0), (31, 5.0), (32, 6.0), (33, 7.0), (30, 8.0)])
        self.assertIn('3 added record(s) given instance ids of their own', out)

    def test_one_mods_bad_records_leave_out_only_its_own(self):
        # mod a's typo, or a label its file doesn't have: a's records left out with a line, b's still combined, and a's
        # whole copy (when it ships one) still combined too
        game = gimk([(0, 1.0, 1)], [b'', b'LI_A001'])
        b = {'records': [{'label': 'modb_pt1', 'x': 60.0, 'y': 4.0, 'z': 5.0}]}
        for bad, line in (({'records': [{'label': 'LI_A001', 'colour': 1}]}, 'left out: a: its a_0_0.json'),
                          ({'records': [{'label': 'new_pt', 'x': 1.0}]}, 'left out: a: its records: label "new_pt"')):
            (recs, labels), out = self.run_both(game, [('a', bad), ('b', b)])
            self.assertIn(line, out)
            self.assertEqual([lab.rstrip(b'\0') for lab in labels], [b'', b'LI_A001', b'modb_pt1'])
        whole = gimk([(0, 1.0, 1), (0, 9.0, 2)], [b'', b'LI_A001', b'MINE'])
        (recs, labels), out = self.run_both(game, [('a', [whole, {'records': [{'label': 'x', 'q': 1}]}]), ('b', b)])
        self.assertEqual([lab.rstrip(b'\0') for lab in labels], [b'', b'LI_A001', b'MINE', b'modb_pt1'])
        # a's records can't be put on, b's JSON has a typo: the JSON lines first, then the records lines, both sides
        (recs, labels), out = self.run_both(game, [('a', {'records': [{'label': 'new_pt', 'x': 1.0}]}),
                                                   ('b', [{'records': [{'label': 'x', 'q': 1}]}, b])])
        self.assertLess(out.index('left out: b: its b_1_0.json'), out.index('left out: a: its records'))
        self.assertEqual([lab.rstrip(b'\0') for lab in labels], [b'', b'LI_A001', b'modb_pt1'])
        # two files of one mod: the bad one left out, the good one kept
        good = {'records': [{'label': 'moda_ok', 'x': 2, 'y': 2, 'z': 2}]}
        (recs, labels), out = self.run_both(game, [('a', [{'records': 5}, good])])
        self.assertEqual([lab.rstrip(b'\0') for lab in labels], [b'', b'LI_A001', b'moda_ok'])
        self.assertIn('left out: a: its a_0_0.json: no "records" or "groups" list', out)

    def test_a_spawn_groups_enemy_by_row_name(self):
        g = {'groups': [{'like': 0, 'enemies': [['@row:yeti', 100]], 'points': [{'x': 1, 'y': 1, 'z': 1}]}]}
        ids = {'a': [{'kind': 'row', 'name': 'yeti', 'number': 4300, 'table': '00000001'}]}
        (_, labels), _ = self.run_both(self.spawn_game(), [('a', g)], ids=ids)
        self.assertEqual(struct.unpack_from('<2I', labels[2]), (4300, 100))
        _, out = self.run_both(self.spawn_game(), [('a', g)], code=2)   # no ids: it names a row nobody declared
        self.assertIn('@row:yeti, which its mod.json does not declare', out)

    # ---- a new location's label, made of the mod and the name ("@label:<name>")

    LOC_A = {'kind': 'row', 'name': 'loc/a', 'number': 467, 'table': '<D12FB959>'}
    TWIN = dict(LOC_A, name='loc/101481')
    NEW = {'x': 1, 'y': 2, 'z': 3, 'size': [4, 5, 6], 'kind': 2, 'type': 5}

    def test_a_label_by_name(self):
        game = gimk([(0, 1.0, 0)], [b'FLD_ZONE01_01'])
        rec = {'records': [dict(self.NEW, label='@label:loc/a'), dict(self.NEW, label='@label:loc/a', x=9)]}
        # two mods, the same name: two labels, and both boxes of each under its own
        (recs, labels), out = self.run_both(game, [('moda', rec), ('modb', rec)],
                                            ids={'moda': [self.LOC_A], 'modb': [dict(self.LOC_A, number=468)]})
        self.assertNotIn('left out:', out)
        want = [label_of(m, 'loc/a').encode() for m in ('moda', 'modb')]
        self.assertEqual([lab.rstrip(b'\0') for lab in labels], [b'FLD_ZONE01_01'] + want)
        self.assertEqual([len(w) for w in want], [15, 15])   # the entry's last byte stays 0, as in the game's
        self.assertEqual([(r[2], r[7]) for r in recs], [(1.0, 0), (1.0, 1), (9.0, 1), (1.0, 2), (9.0, 2)])
        # on an empty base (a region set's, a mod zone's file)
        (_, labels), _ = self.run_both(gimk([], []), [('moda', rec)], ids={'moda': [self.LOC_A]}, zone=20001)
        self.assertEqual([lab.rstrip(b'\0') for lab in labels], want[:1])

    def test_a_label_by_name_that_cant_be_used_says_why(self):
        rec = {'records': [dict(self.NEW, label='@label:loc/a')]}
        own = label_of('moda', 'loc/a').encode()
        game = gimk([(0, 1.0, 0)], [b'FLD_ZONE01_01'])
        for base, ids, why in (
                (game, None, '@label:loc/a, which is not a location'),
                (game, [dict(self.LOC_A, name='loc/b')], '@label:loc/a, which is not a location'),
                (game, [dict(self.LOC_A, table='SEG_ProbeList')], '@label:loc/a, which is not a location'),
                (game, [dict(self.LOC_A, label_taken=True)], "its label's key is another mod's location's too"),
                (gimk([(0, 1.0, 0)], [own]), [self.LOC_A], "whose key is that of the file's label"),
                # two labels with one key (found by search): moda's loc/101481 and modb's loc/6931
                (gimk([(0, 1.0, 0)], [label_of('modb', 'loc/6931').encode()]), [self.LOC_A, self.TWIN],
                 "whose key is that of the file's label"),
                (gimk([(0, 1.0, 0)], [npc_label(b'uni0124_00')], **NPC), [self.LOC_A], 'for the location file'),
                (gimk([(0, 1.0, 0)], [npc_label(b'LI_A001')], esz=20, magic=b'GMIP'), [self.LOC_A],
                 'for the location file')):
            use = {'records': [dict(self.NEW, label='@label:loc/101481')]} if ids and self.TWIN in ids else rec
            _, out = self.run_both(base, [('moda', use)], ids={'moda': ids} if ids else None, code=2)
            self.assertIn(why, out)

    def test_spawn_groups_that_cant_be_put_on_say_why(self):
        pt = [{'x': 1, 'y': 1, 'z': 1}]
        for objs, why in (({'records': [{'label': 'x', 'x': 1, 'y': 1, 'z': 1}]},
                           'its labels are not names, so it takes no records by label (its labels are spawn groups'),
                          ({'groups': [{'like': 5, 'points': pt}]}, '"like" 5 is past the file\'s 2 groups'),
                          ({'groups': [{'points': pt}]}, 'no "like"'),
                          ({'groups': [{'like': 0}]}, 'no "points" list'),
                          ({'groups': [{'like': 0, 'points': [{'x': 1}]}]}, 'point 1: needs x, y and z'),
                          ({'groups': [{'like': 0, 'points': [{'label': 'x', 'x': 1, 'y': 1, 'z': 1}]}]},
                           'unknown key "label"'),
                          ({'groups': [{'like': 0, 'enemies': [[1, 1]] * 4, 'points': pt}]}, '1 to 3 [row, rate]'),
                          ({'groups': [{'like': 0, 'level': [5, 4], 'points': pt}]}, '"level" is not [lowest, highest]'),
                          ({'groups': [{'like': 0, 'words': {'38': 1}, 'points': pt}]}, '"words" takes a word number')):
            _, out = self.run_both(self.spawn_game(), [('a', objs)], code=2)
            self.assertIn(why, out)

    # ---- an empty base (a mod zone's file no mod ships)

    def test_records_on_an_empty_16_byte_file(self):
        # warp-like points: everything but the fields given is zero
        a = {'records': [{'label': 'modw_warp01', 'x': 10, 'y': 20, 'z': 30, 'ry': 1.5, 'size': [4, 5, 6], 'kind': 3,
                          'type': 12},
                         {'label': 'modw_warp02', 'x': -1, 'y': -2, 'z': -3, 'size': [1, 1, 1], 'kind': 1, 'type': 12}]}
        (recs, labels), out = self.run_both(gimk([], []), [('a', a)])
        self.assertEqual(labels, [b'modw_warp01'.ljust(16, b'\0'), b'modw_warp02'.ljust(16, b'\0')])
        self.assertEqual(raw(self.last, 0), struct.pack('<II3f3f3fIII', 0, 0, 10, 20, 30, 0, 1.5, 0, 4, 5, 6, 12, 3, 0))
        self.assertEqual(raw(self.last, 1), struct.pack('<II3f3f3fIII', 0, 0, -1, -2, -3, 0, 0, 0, 1, 1, 1, 12, 1, 1))
        self.assertNotIn('left out:', out)

    def test_an_npc_on_an_empty_20_byte_file_carries_the_zone(self):
        npc = {'label': 'uni9751_00', 'x': 5, 'y': 6, 'z': 7, 'size': [0.01, 0.01, 1.0], 'kind': 4, 'type': 13}
        (recs, labels), _ = self.run_both(gimk([], [], **NPC), [('a', {'records': [npc]})], zone=9100)
        self.assertEqual(labels, [npc_label(b'uni9751_00', 9100)])
        self.assertEqual(raw(self.last, 0),
                         struct.pack('<II3f3f3fIII', 0, 0, 5, 6, 7, 0, 0, 0, 0.01, 0.01, 1.0, 13, 4, 0))
        # a collection point file ('GMIP') is 20 bytes too; no --zone: zone 0
        pt = dict(npc, label='modc_pt01', kind=2, type=7)
        (_, labels), _ = self.run_both(gimk([], [], esz=20, magic=b'GMIP'), [('a', {'records': [pt]})])
        self.assertEqual(labels, [npc_label(b'modc_pt01', 0)])

    def test_a_spawn_group_on_an_empty_enemy_file(self):
        pt = {'x': 10, 'y': 1, 'z': 2, 'size': [8, 1, 8], 'kind': 2, 'type': 5}
        g = {'groups': [{'name': 'first', 'enemies': [[2051, 100]], 'count': 2, 'level': [60, 62], 'words': {'16': 7},
                         'points': [pt, dict(pt, x=11)]}]}
        (recs, labels), _ = self.run_both(gimk([], [], **SPAWN), [('a', g)])
        w = [0] * 38
        w[0], w[1], w[6], w[12], w[13], w[16] = 2051, 100, 2, 60, 62, 7
        self.assertEqual(labels, [struct.pack('<38I', *w)])
        self.assertEqual(raw(self.last, 1), struct.pack('<II3f3f3fIII', 0, 0, 11, 1, 2, 0, 0, 0, 8, 1, 8, 5, 2, 0))
        self.assertEqual([r[7] for r in recs], [0, 0])

    def test_two_mods_on_one_empty_base_combine(self):
        rec = {'x': 1, 'y': 2, 'z': 3, 'size': [1, 1, 1], 'kind': 1, 'type': 12}
        a = {'records': [dict(rec, label='moda_pt')]}
        b = {'records': [dict(rec, label='modb_pt', x=9), dict(rec, label='modb_pt', x=10)]}
        (recs, labels), out = self.run_both(gimk([], [], **NPC), [('a', a), ('b', b)], zone=9100)
        self.assertEqual(labels, [npc_label(b'moda_pt', 9100), npc_label(b'modb_pt', 9100)])
        self.assertEqual([(r[2], r[7]) for r in recs], [(1.0, 0), (9.0, 1), (10.0, 1)])
        self.assertNotIn('left out:', out)

    def test_an_empty_base_refuses_what_it_cant_build(self):
        rec = {'label': 'new_pt', 'x': 1, 'y': 2, 'z': 3, 'size': [1, 1, 1], 'kind': 1, 'type': 12}
        pt = {k: v for k, v in rec.items() if k != 'label'}
        needs = 'a new one in a file with no records needs x, y, z, size (three), kind and type'
        for base, objs, why in (
                (gimk([], []), {'records': [{k: v for k, v in rec.items() if k != 'type'}]}, needs),
                (gimk([], []), {'records': [dict(rec, size=2.0)]}, needs),
                (gimk([], [], **NPC), {'records': [{k: v for k, v in rec.items() if k != 'kind'}]}, needs),
                (gimk([], [], **SPAWN), {'groups': [{'enemies': [[1, 100]], 'count': 1,
                                                     'points': [{k: v for k, v in pt.items() if k != 'type'}]}]},
                 'point 1: ' + needs),
                (gimk([], [], **SPAWN), {'groups': [{'enemies': [[1, 100]], 'points': [pt]}]},
                 'a new one in a file with no groups needs "enemies" and "count"'),
                (gimk([], [], **SPAWN), {'groups': [{'like': 0, 'enemies': [[1, 100]], 'count': 1, 'points': [pt]}]},
                 '"like" 0 is past the file\'s 0 groups'),
                (gimk([], [], **SPAWN), {'records': [rec]}, 'its labels are not names'),
                (gimk([], []), {'groups': [{'enemies': [[1, 100]], 'count': 1, 'points': [pt]}]},
                 '"groups" are for the enemy spawn file only'),
                (self.spawn_game(), {'groups': [{'enemies': [[1, 100]], 'count': 1, 'points': [pt]}]}, 'no "like"')):
            with self.subTest(why=why, objs=objs):
                _, out = self.run_both(base, [('a', objs)], code=2)
                self.assertIn(why, out)

    # ---- a mod region set's files: an empty base from bdat_gimk_empty, labels with a zone of their own

    def empty(self, magic):
        out = Path(tempfile.mkdtemp(dir=self.dir)) / 'empty.gimk'
        subprocess.run(self.c + ['gimk-empty', magic, str(out)], check=True)
        return out.read_bytes()

    def test_the_empty_base_of_each_kind(self):
        for magic, esz in (('GMIP', 20), ('GMLD', 16), ('SEPO', 16), ('TBOX', 16), ('GMNP', 20), ('GMEP', 152)):
            with self.subTest(magic=magic):
                b = self.empty(magic)
                want = (b'SPT ' + struct.pack('<III', 1, 2, 0) + b'GIMK' + struct.pack('<HHII', 1, 0, 16, 0) +
                        magic.encode() + struct.pack('<HHII', 5 if magic == 'GMEP' else 1, 0, 16, 0))
                self.assertEqual(b, want)
                self.assertEqual(read(b), ([], []))
                rec = {'label': 'x1', 'x': 1, 'y': 2, 'z': 3, 'size': [1, 1, 1], 'kind': 1, 'type': 4}
                if esz == 152:
                    continue
                (recs, labels), _ = self.run_both(b, [('a', {'records': [rec]})], zone=20240)
                self.assertEqual(len(labels[0]), esz)

    def test_collection_points_of_a_set_from_records_only(self):
        # gimmick/20240/arrangement_itempopdata: the labels name rows of Primordia's item lists, so they carry 1501
        pt = {'x': 10, 'y': 20, 'z': 30, 'size': [1, 0.1, 0], 'kind': 1, 'type': 4, 'zone': 1501}
        a = {'records': [dict(pt, label='LI_A001'), dict(pt, label='LI_A002', x=11), dict(pt, label='LI_A002', x=12),
                         dict(pt, label='modc_own', x=13, zone=None)]}
        del a['records'][3]['zone']
        (recs, labels), out = self.run_both(self.empty('GMIP'), [('a', a)], zone=20240)
        self.assertEqual(labels, [npc_label(b'LI_A001'), npc_label(b'LI_A002'), npc_label(b'modc_own', 20240)])
        self.assertEqual(raw(self.last, 0), struct.pack('<II3f3f3fIII', 0, 0, 10, 20, 30, 0, 0, 0, 1, 0.1, 0, 4, 1, 0))
        self.assertEqual([(r[2], r[7]) for r in recs], [(10.0, 0), (11.0, 1), (12.0, 1), (13.0, 2)])
        self.assertNotIn('left out:', out)
        # two mods' points in one set combine; a zone on a file that has labels replaces the copied one
        b = {'records': [dict(pt, label='LI_B001', zone=1601)]}
        (_, labels), _ = self.run_both(self.empty('GMIP'), [('a', a), ('b', b)], zone=20240)
        self.assertEqual(labels[-1], npc_label(b'LI_B001', 1601))
        game = gimk([(0, 1.0, 0)], [npc_label(b'LI_X')], esz=20, magic=b'GMIP')
        (_, labels), _ = self.run_both(game, [('a', {'records': [dict(pt, label='LI_Y', zone=2001)]})], zone=1501)
        self.assertEqual(labels, [npc_label(b'LI_X'), npc_label(b'LI_Y', 2001)])

    def test_two_whole_copies_of_a_set_file_combine_on_its_empty_base(self):
        # two mods each ship gimmick/<set>/arrangement_itempopdata.gimk whole: every label of both is kept, and the same
        # label with the same records once
        lab = [npc_label(b'LI_A001'), npc_label(b'LI_A002')]
        a = gimk([(0, 1.0, 0), (0, 2.0, 1)], lab, esz=20, magic=b'GMIP')
        b = gimk([(0, 1.0, 0), (0, 9.0, 1)], [lab[0], npc_label(b'LI_B001')], esz=20, magic=b'GMIP')
        (recs, labels), out = self.run_both(self.empty('GMIP'), [('a', a), ('b', b)], zone=20240)
        self.assertEqual(labels, [lab[0], lab[1], npc_label(b'LI_B001')])
        self.assertEqual([(r[2], r[7]) for r in recs], [(1.0, 0), (2.0, 1), (9.0, 2)])
        self.assertNotIn('left out:', out)

    def test_a_zone_that_cant_be_used_says_why(self):
        pt = {'x': 1, 'y': 2, 'z': 3, 'size': [1, 1, 1], 'kind': 1, 'type': 4}
        ip = self.empty('GMIP')
        for base, recs, why in (
                (self.empty('GMLD'), [dict(pt, label='A', zone=1501)],
                 '"zone" is only for a file whose labels carry one (npcpopdata, itempopdata)'),
                (gimk([(0, 1.0, 0)], [npc_label(b'LI_X')], esz=20, magic=b'GMIP'), [{'label': 'LI_X', 'zone': 1501}],
                 'label "LI_X" is in the file: "zone" is only for a new label'),
                (ip, [dict(pt, label='A', zone=1501), dict(pt, label='A', zone=1601)],
                 'label "A": "zone" 1601, but the label has 1501'),
                (ip, [dict(pt, label='A'), dict(pt, label='A', zone=1601)],
                 'label "A": "zone" 1601, but the label has 20240'),
                (ip, [dict(pt, label='A', zone=-1)], '"zone" is not a whole number from 0'),
                (ip, [dict(pt, label='A', zone=1.5)], '"zone" is not a whole number from 0')):
            with self.subTest(why=why):
                _, out = self.run_both(base, [('a', {'records': recs})], zone=20240, code=2)
                self.assertIn(why, out)
        # a group's point takes no zone
        g = {'groups': [{'enemies': [[1, 100]], 'count': 1, 'points': [dict(pt, zone=1501)]}]}
        _, out = self.run_both(self.empty('GMEP'), [('a', g)], code=2)
        self.assertIn('unknown key "zone"', out)

    def test_type_sets_the_word_at_44(self):
        game = gimk([(0, 1.0, 0)], [b'LOC_A'])
        a = {'records': [{'label': 'LOC_A', 'type': 0xDEADBEEF}, {'label': 'NEW', 'x': 1, 'y': 1, 'z': 1, 'type': 9}]}
        self.run_both(game, [('a', a)])
        self.assertEqual([struct.unpack_from('<I', raw(self.last, i), 44)[0] for i in range(2)], [0xDEADBEEF, 9])
        self.assertEqual(struct.unpack_from('<I', raw(self.last, 1), 48)[0], 2)   # kind from the template
        _, out = self.run_both(game, [('a', {'records': [{'label': 'LOC_A', 'type': -1}]})], code=2)
        self.assertIn('"type" is not a whole number from 0', out)

    def test_a_group_without_like_leaves_out_only_its_file(self):
        # in a file with groups, "like" is refused while reading: that JSON file is left out, the mod's others kept
        pt = {'x': 10, 'y': 1, 'z': 2}
        a = {'groups': [{'name': 'nolike', 'enemies': [[1, 100]], 'count': 1, 'points': [pt]}]}
        b = {'groups': [{'name': 'kept', 'like': 0, 'enemies': [[2051, 100]], 'count': 2, 'points': [pt]}]}
        (recs, labels), out = self.run_both(self.spawn_game(), [('m', [a, b])])
        self.assertIn('left out: m: its m_0_0.json: group 1: no "like"', out)
        self.assertNotIn('m_0_1.json', out)
        self.assertNotIn('its records', out)
        self.assertEqual(len(labels), 3)
        self.assertEqual(struct.unpack_from('<I', labels[2], 0)[0], 2051)
        self.assertEqual(struct.unpack_from('<I', labels[2], 24)[0], 2)
        self.assertEqual((recs[-1][2], recs[-1][7]), (10.0, 2))

    def test_points_of_a_group_in_a_file_with_groups_but_no_records(self):
        game = gimk([], [group(7)], **SPAWN)
        pt = {'x': 10, 'y': 1, 'z': 2, 'size': [8, 1, 8], 'kind': 2, 'type': 5}
        g = {'groups': [{'like': 0, 'enemies': [[2051, 100]], 'points': [pt]}]}
        (recs, labels), _ = self.run_both(game, [('a', g)])
        self.assertEqual(labels[1][24:], group(7)[24:])   # a copy of group 0 but its enemies
        self.assertEqual(raw(self.last, 0), struct.pack('<II3f3f3fIII', 0, 0, 10, 1, 2, 0, 0, 0, 8, 1, 8, 5, 2, 1))
        part = {'groups': [{'like': 0, 'points': [pt, {k: v for k, v in pt.items() if k != 'kind'}]}]}
        _, out = self.run_both(game, [('a', part)], code=2)
        self.assertIn('point 2: a new one in a file with no records needs x, y, z, size (three), kind and type', out)

    def test_a_zone_that_is_not_a_number_is_refused(self):
        d = Path(tempfile.mkdtemp(dir=self.dir))
        (d / 'game.gimk').write_bytes(gimk([], []))
        for z in ('abc', '12x', '', '-1', '4294967296'):
            for side, cmd in (('c', self.c), ('py', self.py)):
                with self.subTest(zone=z, side=side):
                    r = subprocess.run(cmd + ['gimk', str(d / 'game.gimk'), str(d / 'out.gimk'), '--zone=' + z],
                                       capture_output=True, text=True)
                    self.assertEqual(r.returncode, 1, r.stdout + r.stderr)
                    self.assertIn('bad --zone', r.stdout)

    # ---- the two implementations on random mods

    def test_c_and_reference_agree_on_random_mods(self):
        rnd = random.Random(11)
        for case in range(60):
            esz, magic = rnd.choice(((16, b'GMLD'), (20, b'GMNP'), (152, b'GMEP')))
            nl = rnd.randint(2, 6)
            labels = [(group(rnd.randint(1, 9)) if esz == 152 else
                       npc_label(b'L%02d' % k) if esz == 20 else b'L%02d' % k) for k in range(nl)]
            numbered = rnd.random() < 0.3
            recs = [((1000 + i) if numbered else 0, float(i), rnd.randrange(nl)) for i in range(rnd.randint(1, 9))]
            game = gimk(recs, labels, esz=esz, magic=magic)
            mods = []
            for k in range(rnd.randint(1, 3)):
                if rnd.random() < 0.5:   # a whole copy with random edits
                    r2, l2 = list(recs), list(labels)
                    for _ in range(rnd.randint(1, 4)):
                        op = rnd.randrange(4)
                        if op == 0 and r2:
                            i = rnd.randrange(len(r2))
                            r2[i] = (r2[i][0], float(rnd.randint(50, 60)), r2[i][2])
                        elif op == 1 and r2:
                            del r2[rnd.randrange(len(r2))]
                        elif op == 2:
                            r2.append((rnd.choice((0, 1001, 1100)), float(rnd.randint(70, 72)), rnd.randrange(len(l2))))
                        else:
                            l2.append(group(rnd.randint(1, 3)) if esz == 152 else
                                      npc_label(b'M%d' % rnd.randint(0, 2)) if esz == 20 else b'M%d' % rnd.randint(0, 2))
                            r2.append((0, float(rnd.randint(80, 82)), len(l2) - 1))
                    mods.append(('m%d' % k, gimk(r2, l2, esz=esz, magic=magic)))
                elif esz == 152:   # spawn groups
                    mods.append(('m%d' % k, {'groups': [
                        {'like': rnd.randrange(nl), 'level': [rnd.randint(1, 5), 9],
                         'enemies': [[rnd.randint(1, 4), 100]] * rnd.randint(0, 1) or [[5, 50]],
                         'points': [{'x': rnd.randint(1, 3), 'y': 0, 'z': 0, 'ry': 0.25}] * rnd.randint(1, 2)}
                        for _ in range(rnd.randint(1, 2))]}))
                else:   # records by label: a game label's fields, new labels
                    objs = []
                    for _ in range(rnd.randint(1, 3)):
                        if rnd.random() < 0.4:
                            objs.append({'label': 'L%02d' % rnd.randrange(nl), 'size': rnd.choice((2.5, [1, 2, 3]))})
                        else:
                            objs.append({'label': 'N%d' % rnd.randint(0, 2), 'x': rnd.randint(90, 92), 'y': 1.5,
                                         'z': -2, 'kind': rnd.randint(1, 2)})
                    mods.append(('m%d' % k, {'records': objs}))
            with self.subTest(case=case):
                d = Path(tempfile.mkdtemp(dir=self.dir))
                (d / 'game.gimk').write_bytes(game)
                args = []
                for nm, data in mods:
                    p = d / (nm + ('.json' if isinstance(data, dict) else '.gimk'))
                    if isinstance(data, dict):
                        p.write_text(json.dumps(data))
                    else:
                        p.write_bytes(data)
                    args.append(nm + '=' + str(p))
                res = []
                for cmd, out in ((self.c, d / 'c.gimk'), (self.py, d / 'p.gimk')):
                    r = subprocess.run(cmd + ['gimk', str(d / 'game.gimk'), str(out)] + args, capture_output=True,
                                       text=True)
                    lines = [cut(ln[5:]) for ln in r.stdout.splitlines() if ln.startswith('note ')]
                    res.append((r.returncode, out.read_bytes() if r.returncode == 0 else None,
                                lines if r.returncode == 0 else None))
                self.assertEqual(res[0], res[1], (mods, res[0][2], res[1][2]))


if __name__ == '__main__':
    unittest.main()
