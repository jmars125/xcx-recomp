"""The data table merge's side of the numbers handed out to content mods (runtime/bdat_merge.c, docs/mod-ids.md):
'@kind:name' in JSON tables, local numbers moved, new tables, rows put at the ids they were given, spare game rows two
mods take, values two mods' added rows share. Made-up tables under the names of the game's that the rules know.

The C check (tests/bdat_merge_check.c, clang as tests/bdat_merge_test.py finds it) runs the cases; with
XCX_BDAT_MERGE_PY=<script> a script with the same command line runs them instead. With both, test_c_and_script_agree
also compares the two on random cases byte for byte.
"""
import json
import os
import random
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from bdat_merge_test import ROOT, Table, write_file, read_file, mm3, clang   # noqa: E402
from gimk_ref import label_of   # noqa: E402

NAMES = 0x97991FA4          # FLD_FieldNameList: region id = row id
COND = 0x7A058ADA           # FLD_NameCondition, pointed at by FieldNameList.nameCondition
WEATHER = 0xFC830E48        # FLD_WeatherRefer: column 0x8C44DF98 holds a region
REWARD = 0xFA12D19B         # SEG_ExploreReward: zone, flag_index
SLOT = 0xF63C8049           # FnetVeinList: spare rows content mods take over
TEXT = 0xF05B0D47           # place names (a table other tables point at by row id)
H_COND = mm3(b'nameCondition')
H_ZONE = mm3(b'zone')
H_FLAG = 0x91C93FAD
H_NAME = mm3(b'name')
H_FLG = mm3(b'flg')
VEIN = 0xF63C8049           # FnetVeinList: a FrontierNav site's number is its row id (base 0)
V_LOC, V_SITE, V_LINK0, V_LINK1, V_LINK2, V_LINK3 = 0xDBAF43F0, 0xBF16FE7D, 0x3791D641, 0xF14C0AAC, 0x38E329FD, 0xD270368A
LOCATIONS = 0xD12FB959      # a location's id is its row id; LOC_MENU's rows go with it
L_ID, L_FLAG, L_SPOT = 0x9759C6FA, 0xBC943D14, 0x655B3679
LOC_MENU = 0x06FBB0CF
PROBES = 0x8B4096AE         # SEG_ProbeList: a probe hexagon's segment id is its row id
P_SITE = 0x073607AA
X_TYPE, X_SEG, X_LOC = 0x5BF33ED8, 0x70BAC821, 0x018D2A75   # a hexagon's type, segment id, field location
MAPINFO, M_LOC = 0x097D1D32, 0x70F37937


def game():
    names = Table(NAMES, [(0x11, 9), (H_NAME, 2), (H_COND, 2), (H_FLG, 2)],
                  [(0x9000 + r, 500 + r, r, 6148 + r) for r in range(23)])
    cond = Table(COND, [(0x12, 9), (0x13, 2)], [(0x9100 + r, r) for r in range(21)])
    weather = Table(WEATHER, [(0x14, 9), (0x8C44DF98, 1), (0x15, 1)], [(0x9200 + r, r + 1, 2) for r in range(19)])
    reward = Table(REWARD, [(0x16, 9), (H_ZONE, 1), (H_FLAG, 13)], [(0x9300 + r, 2 + r // 4, r + 1) for r in range(12)])
    slot = Table(SLOT, [(0x17, 9), (0x18, 2), (H_ZONE, 1)], [(0x9400 + r, 0, 0) for r in range(10)])
    text = Table(TEXT, [(0x19, 9), (0x1A, 7)], [(0x9500 + r, b'place %d' % r) for r in range(30)])
    return [names, cond, weather, reward, slot, text]


def region_mod(tag, regions=(24, 25), flag=0xC000, reward=0x8000, text0=31, cond0=22, slot=None):
    """A region mod as its author writes it, with hand-picked numbers: per region a FieldNameList row (at its id),
    a name condition and a place-name row (appended), a weather row and two reward rows; the region's flag in flg."""
    t = game()
    names, cond, weather, rew, sl, text = t
    for i, z in enumerate(regions):
        names.rows.append((mm3(b'%s names %d' % (tag, i)), text0 + i, cond0 + i, flag + i))
        cond.rows.append((mm3(b'%s cond %d' % (tag, i)), text0 + i))
        text.rows.append((mm3(b'%s text %d' % (tag, i)), b'%s %d' % (tag, i)))
        weather.rows.append((mm3(b'%s weather %d' % (tag, i)), z, 2))
        for j in range(2):
            rew.rows.append((mm3(b'%s reward %d %d' % (tag, i, j)), z, reward + 2 * i + j))
    if slot is not None:
        sl.rows[slot] = (sl.rows[slot][0], 700, regions[0])
    return t


def ids_of(regions=(24, 25), flag=0xC000, reward=0x8000, text0=31, cond0=22, given=None, names=None):
    """The ids entries of region_mod's numbers; given: (regions, flag, reward, text0, cond0) handed out."""
    g = given or (regions, flag, reward, text0, cond0)
    nm = names or ['r%d' % i for i in range(len(regions))]
    out = []
    for i in range(len(regions)):
        out.append({'kind': 'region', 'name': nm[i], 'local': regions[i], 'number': g[0][i]})
        out.append({'kind': 'flag', 'name': 'seen/' + nm[i], 'local': flag + i, 'number': g[1] + i})
        for j in range(2):
            out.append({'kind': 'reward', 'name': '%s/%d' % (nm[i], j), 'local': reward + 2 * i + j,
                        'number': g[2] + 2 * i + j})
        out.append({'kind': 'row', 'name': 'text/' + nm[i], 'table': '<%08X>' % TEXT, 'local': text0 + i,
                    'number': g[3] + i, 'refs': ['<%08X>.<%08X>' % (NAMES, H_NAME), '<%08X>.<%08X>' % (COND, 0x13)]})
        out.append({'kind': 'row', 'name': 'cond/' + nm[i], 'table': '<%08X>' % COND, 'local': cond0 + i,
                    'number': g[4] + i})
    return out


def engines():
    """Every engine there is: ('c', clang) and ('py', script)."""
    out = []
    if clang():
        out.append(('c', clang()))
    if os.environ.get('XCX_BDAT_MERGE_PY'):
        out.append(('py', os.environ['XCX_BDAT_MERGE_PY']))
    return out


# rows by name ("$name") and the ends command are the C engine's: the Python reference has neither
needs_c = unittest.skipUnless(clang(), 'needs clang: rows by name are the C engine\'s')


def json_of(t, cells=None, table=None):
    """t as bdat-toolset JSON; cells {(row, col): value} put in (names); table: a "table" name of its own."""
    rows = []
    for i, r in enumerate(t.rows):
        row = {'$id': t.base + i}
        for c, ((h, ty), v) in enumerate(zip(t.cols, r)):
            v = '<%08X>' % v if ty == 9 else v.decode() if ty in (7, 11) else v
            row['<%08X>' % h] = cells.get((i, c), v) if cells else v
        rows.append(row)
    d = {'schema': [{'name': '<%08X>' % h, 'type': ty} for h, ty in t.cols], 'rows': rows}
    if table:
        d['table'] = table
    return json.dumps(d)


@unittest.skipUnless(engines(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG) or XCX_BDAT_MERGE_PY')
class ModIds(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = Path(cls.tmp.name)
        cls.cmds = {}
        for kind, path in engines():
            if kind == 'py':
                cls.cmds['py'] = [sys.executable, path]
                continue
            exe = cls.dir / ('bdat_merge_check' + ('.exe' if os.name == 'nt' else ''))
            rt = ROOT / 'runtime'
            subprocess.run([path, '-O1', '-Wall', '-Werror', f'-I{rt}', str(ROOT / 'tests/bdat_merge_check.c'),
                            str(rt / 'bdat_merge.c'), str(rt / 'gimk_merge.c'), '-o', str(exe)], check=True)
            cls.cmds['c'] = [str(exe)]
        cls.cmd = cls.cmds.get('c') or cls.cmds['py']

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def run_merge(self, cmd, base, mods, ids, tag='m', more=()):
        """mods: (name, tables or None, {stem: json text}) highest priority first; ids: {name: entries}."""
        d = self.dir / tag
        d.mkdir(exist_ok=True)
        (d / 'ids.json').write_text(json.dumps(ids))
        (d / 'game.bdat').write_bytes(write_file(base))
        args = cmd + ['merge', str(d / 'game.bdat'), str(d / 'out.bdat'), '--ids=' + str(d / 'ids.json'), *more]
        for name, tables, jsons in mods:
            if tables is not None:
                (d / (name + '.bdat')).write_bytes(write_file(tables))
                args.append('%s=%s' % (name, d / (name + '.bdat')))
            for stem, text in sorted((jsons or {}).items()):
                (d / name).mkdir(exist_ok=True)
                (d / name / (stem + '.json')).write_text(text)
                args.append('%s=%s' % (name, d / name / (stem + '.json')))
        r = subprocess.run(args, capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        notes = [x[5:] for x in r.stdout.splitlines() if x.startswith('note ')]
        return (d / 'out.bdat').read_bytes(), notes

    def merge(self, base, mods, ids, *more):
        out, notes = self.run_merge(self.cmd, base, mods, ids, more=more)
        return {t.name: t for t in read_file(out)}, notes

    def has(self, notes, *parts):
        self.assertTrue(any(all(p in n for p in parts) for n in notes), '%s not in %s' % (parts, notes))

    # ---- two region mods with the same hand-picked numbers

    @needs_c
    def test_a_row_of_an_older_whole_table_finds_its_number(self):
        # the mod's copy is from before the game got condition rows 20 and 21 (its own row was number 20 then)
        g, m = game(), game()
        del m[1].rows[19:]
        m[1].rows.append((0x5001, 777))                       # its row 19, declared
        end = g[1].base + len(g[1].rows)
        local = g[1].base + 19

        def ids(number):
            return {'a': [{'kind': 'row', 'name': 'cond', 'table': '<%08X>' % COND, 'local': local, 'number': number}]}
        m[0].rows[3] = m[0].rows[3][:2] + (local,) + m[0].rows[3][3:]      # points at it
        for number in (end, end + 3):
            out, notes = self.merge(g, [('a', m, {})], ids(number))
            self.assertEqual(out[COND].rows[:len(g[1].rows)], g[1].rows)
            self.assertEqual(out[COND].rows[number - g[1].base], (0x5001, 777))
            self.assertEqual(out[NAMES].rows[3][2], number)
            self.assertEqual([r[2] for i, r in enumerate(out[NAMES].rows) if i != 3], [r[2] for i, r in enumerate(g[0].rows) if i != 3])
            self.assertFalse([n for n in notes if n.startswith(('left out', 'caveat'))], notes)
        # given the number its file uses, which is the game's now: the row is there, and the report says what finds it
        out, notes = self.merge(g, [('a', m, {})], ids(local))
        self.assertEqual(out[COND].rows, g[1].rows + [(0x5001, 777)])
        self.has(notes, 'left out: a: its row "cond"', 'the game has a row of its own at the number it was given')
        self.has(notes, 'caveat: a: table %08X: 1 of the rows it adds comes after' % COND)

    @needs_c
    def test_a_declared_row_is_never_the_games_with_another_key(self):
        g, m = game(), game()
        m[1].rows[20] = (0x5001, 20)                          # all else in it is the game's row 21's
        local = g[1].base + 20
        ids = {'a': [{'kind': 'row', 'name': 'cond', 'table': '<%08X>' % COND, 'local': local, 'number': local + 1}]}
        out, notes = self.merge(g, [('a', m, {})], ids)
        self.assertEqual(out[COND].rows, g[1].rows + [(0x5001, 20)])

    def test_two_mods_with_the_same_numbers_combine_once_the_lower_ones_move(self):
        a, b = region_mod(b'a'), region_mod(b'b')
        ids = {'a': ids_of(), 'b': ids_of(given=((26, 27), 0xC002, 0x8004, 33, 24))}
        t, notes = self.merge(game(), [('a', a, None), ('b', b, None)], ids)
        names = t[NAMES]
        self.assertEqual(len(names.rows), 27)
        self.assertEqual([r[1:] for r in names.rows[23:]],
                         [(31, 22, 0xC000), (32, 23, 0xC001), (33, 24, 0xC002), (34, 25, 0xC003)])
        self.assertEqual([r[1] for r in t[COND].rows[21:]], [31, 32, 33, 34])
        self.assertEqual([r[1] for r in t[TEXT].rows[30:]], [b'a 0', b'a 1', b'b 0', b'b 1'])
        self.assertEqual(sorted(r[1] for r in t[WEATHER].rows[19:]), [24, 25, 26, 27])
        self.assertEqual(sorted(r[2] for r in t[REWARD].rows[12:]), list(range(0x8000, 0x8008)))
        self.assertFalse([n for n in notes if 'caveat' in n or 'left out' in n], notes)

    def test_either_priority_gives_each_mod_its_own_rows(self):
        a, b = region_mod(b'a'), region_mod(b'b')
        ids = {'b': ids_of(), 'a': ids_of(given=((26, 27), 0xC002, 0x8004, 33, 24))}
        t, _ = self.merge(game(), [('b', b, None), ('a', a, None)], ids)
        self.assertEqual([r[1] for r in t[TEXT].rows[30:]], [b'b 0', b'b 1', b'a 0', b'a 1'])
        self.assertEqual(t[NAMES].rows[25][1:3], (33, 24))

    def test_a_gap_left_by_a_mod_that_is_off_is_filled(self):
        b = region_mod(b'b')
        ids = {'b': ids_of(given=((26, 27), 0xC002, 0x8004, 33, 24))}
        t, notes = self.merge(game(), [('b', b, None)], ids)
        names = t[NAMES]
        self.assertEqual(len(names.rows), 27)
        self.assertEqual(names.rows[23][1:], game()[0].rows[19][1:])   # a copy of the placeholder region 20
        self.assertEqual(names.rows[25][1:], (33, 24, 0xC002))
        self.assertEqual(len({r[0] for r in names.rows}), 27)           # keys stay unique
        self.assertEqual([r[1] for r in t[TEXT].rows[32:34]], [b'b 0', b'b 1'])

    # ---- names in JSON tables

    def test_names_in_json_cells_and_a_new_table_named_after_a_region(self):
        g = game()
        w = g[2]
        w.rows.append((0x99990001, 24, 2))
        new = Table(mm3(b'SEG_TerminalZone26'), [(0x1B, 9), (H_ZONE, 1), (0x1C, 2)], [(0x99990002, 24, 0xC000)])
        cells = {(19, 1): '@region:isle'}
        jsons = {'%08X' % WEATHER: json_of(w, cells),
                 'hexes': json_of(new, {(0, 1): '@region:isle', (0, 2): '@flag:hex'},
                                  table='SEG_TerminalZone@region:isle')}
        ids = {'n': [{'kind': 'region', 'name': 'isle', 'number': 30}, {'kind': 'flag', 'name': 'hex', 'number': 0xC123}]}
        t, notes = self.merge(game(), [('n', None, jsons)], ids)
        self.assertEqual(t[WEATHER].rows[19][1], 30)
        self.assertIn(mm3(b'SEG_TerminalZone30'), t)
        self.assertEqual(t[mm3(b'SEG_TerminalZone30')].rows[0][1:], (30, 0xC123))

    @needs_c
    def test_a_setting_cell_is_the_flag_its_mod_json_answers_with_that_setting(self):
        # docs/mod-settings.md, "Conditions that follow a setting": "@setting:<field>[=<option>]" in a cell is the
        # number of the flag declared with that "answer"; none declared leaves the table out, saying which to declare
        new = Table(mm3(b'SEG_TerminalZone26'), [(0x1B, 9), (H_ZONE, 1), (0x1C, 2)],
                    [(0x99990002, 24, 0), (0x99990003, 24, 0)])
        jsons = {'hexes': json_of(new, {(0, 2): '@setting:al=meets', (1, 2): '@setting:extra'},
                                  table='SEG_TerminalZone26')}
        ids = {'n': [{'kind': 'flag', 'name': 'al-meets', 'number': 0xC123, 'answer': '@setting:al=meets'},
                     {'kind': 'flag', 'name': 'extra', 'number': 0xC124, 'answer': '@setting:extra'},
                     {'kind': 'flag', 'name': 'plain', 'number': 0xC125}]}
        t, notes = self.merge(game(), [('n', None, jsons)], ids)
        self.assertEqual([r[2] for r in t[mm3(b'SEG_TerminalZone26')].rows], [0xC123, 0xC124])
        self.assertFalse([n for n in notes if 'left out' in n], notes)
        # the same text names a next-start field too: the declared flag's number wins over the field's value
        t, notes = self.merge(game(), [('n', None, jsons)], ids, '--setting=n:al=meets:1:0:1', '--setting=n:extra:7:0:9')
        self.assertEqual([r[2] for r in t[mm3(b'SEG_TerminalZone26')].rows], [0xC123, 0xC124])
        self.assertFalse([n for n in notes if 'left out' in n], notes)
        jsons = {'hexes': json_of(new, {(0, 2): '@setting:al=absent', (1, 2): '@flag:plain'},
                                  table='SEG_TerminalZone26')}
        t, notes = self.merge(game(), [('n', None, jsons)], ids)
        self.has(notes, 'left out', 'names @setting:al=absent, but no flag its mod.json declares has that answer',
                 '"answer": "@setting:al=absent"')
        self.assertNotIn(mm3(b'SEG_TerminalZone26'), t)

    def test_tables_named_after_region_sets_of_one_name(self):
        # two mods, each with the item list of a set it calls "ashen" (the game reads Litemlist<number>): two tables
        item = Table(mm3(b'Litemlist1501'), [(0x1B, 9), (0x1C, 2)], [(0x99990002, 5)])
        lists = {k: {'items': json_of(item, {(0, 1): v}, table='Litemlist@set:ashen')}
                 for k, v in (('x', 7), ('y', '@set:ashen'))}
        ids = {'x': [{'kind': 'set', 'name': 'ashen', 'number': 20000}],
               'y': [{'kind': 'set', 'name': 'ashen', 'number': 20001}]}
        mods = [(k, None, lists[k]) for k in 'xy']
        t, notes = self.merge(game(), mods, ids)
        self.assertEqual(t[mm3(b'Litemlist20000')].rows, [(0x99990002, 7)])
        self.assertEqual(t[mm3(b'Litemlist20001')].rows, [(0x99990002, 20001)])
        self.assertFalse([n for n in notes if 'left out' in n or 'caveat' in n], notes)
        outs = [self.run_merge(c, game(), mods, ids, tag='set-' + e) for e, c in sorted(self.cmds.items())]
        for o in outs[1:]:   # the C engine and the script, byte for byte
            self.assertEqual(o, outs[0])

    def test_a_sets_own_list_without_row_numbers(self):
        # the item list of a set by name, as making-a-region-mod.md step 6 has it: rows without "$id", from 1
        items = json.dumps({'table': 'Litemlist@set:ashen', 'schema': [{'name': '<0000001B>', 'type': 9},
                                                                        {'name': '<0000001C>', 'type': 2}],
                            'rows': [{'<0000001B>': '<99990002>', '<0000001C>': 27},
                                     {'<0000001B>': '<99990003>', '<0000001C>': '@set:ashen'}]})
        ids = {'x': [{'kind': 'set', 'name': 'ashen', 'number': 20005}]}
        t, notes = self.merge(game(), [('x', None, {'items': items})], ids)
        got = t[mm3(b'Litemlist20005')]
        self.assertEqual((got.base, got.rows), (1, [(0x99990002, 27), (0x99990003, 20005)]))
        self.assertFalse([n for n in notes if 'left out' in n or 'caveat' in n], notes)

    def test_a_name_no_mod_json_declares_leaves_its_table_out(self):
        w = game()[2]
        w.rows.append((0x99990001, 24, 2))
        jsons = {'%08X' % WEATHER: json_of(w, {(19, 1): '@region:nowhere'})}
        t, notes = self.merge(game(), [('n', None, jsons)], {'n': []})
        self.has(notes, 'left out', 'names @region:nowhere, which its mod.json does not declare')
        self.assertEqual(len(t[WEATHER].rows), 19)

    def test_names_in_a_table_of_only_some_rows(self):
        # two mods each add a weather row for "their" region with a table of only some rows; both pick 24
        patch = lambda key, region: json.dumps({'patch': True, 'rows': [
            {'<00000014>': '<%08X>' % key, '<8C44DF98>': region, '<00000015>': 3}]})
        ids = {'x': [{'kind': 'region', 'name': 'isle', 'number': 24}],
               'y': [{'kind': 'region', 'name': 'isle', 'number': 26}]}
        t, notes = self.merge(game(), [('x', None, {'%08X' % WEATHER: patch(0x99990001, '@region:isle')}),
                                       ('y', None, {'%08X' % WEATHER: patch(0x99990002, '@region:isle')})], ids)
        added = {r[0]: r[1:] for r in t[WEATHER].rows[19:]}
        self.assertEqual(added, {0x99990001: (24, 3), 0x99990002: (26, 3)})
        self.assertFalse([n for n in notes if 'left out' in n], notes)

    # ---- rows added by name ("$name"; docs/mod-ids.md, "Names in place of numbers")

    def name_only(self, tag, key):
        """A region and its place name added by name only: the region's row and the name's row say "$name"."""
        return {'%08X' % NAMES: json.dumps({'patch': True, 'rows': [
                    {'$name': 'isle', '<00000011>': '<%08X>' % key, '<%08X>' % H_NAME: '@row:text/isle',
                     '<%08X>' % H_COND: 21 + (key & 15), '<%08X>' % H_FLG: 0xC000 + (key & 15)}]}),
                '%08X' % TEXT: json.dumps({'patch': True, 'rows': [
                    {'$name': 'text/isle', '<00000019>': '<%08X>' % (key + 1), '<0000001A>': '%s isle' % tag}]})}

    @needs_c
    def test_rows_named_by_name_go_to_the_numbers_given(self):
        # both mods add their region and its name as the row after the game's last; neither writes a number
        ids = {'x': [{'kind': 'region', 'name': 'isle', 'number': 24},
                     {'kind': 'row', 'name': 'text/isle', 'table': '<%08X>' % TEXT, 'number': 31}],
               'y': [{'kind': 'region', 'name': 'isle', 'number': 25},
                     {'kind': 'row', 'name': 'text/isle', 'table': '<%08X>' % TEXT, 'number': 32}]}
        t, notes = self.merge(game(), [('x', None, self.name_only('x', 0x99990001)),
                                       ('y', None, self.name_only('y', 0x99990003))], ids)
        self.assertEqual([r[:2] for r in t[NAMES].rows[23:]], [(0x99990001, 31), (0x99990003, 32)])
        self.assertEqual([r[1] for r in t[TEXT].rows[30:]], [b'x isle', b'y isle'])
        self.assertFalse([n for n in notes if 'caveat' in n or 'left out' in n], notes)

    @needs_c
    def test_a_named_row_past_a_gap_is_put_at_its_number(self):
        # x is off: y's numbers are past x's, and its rows land there with gap rows before them
        ids = {'y': [{'kind': 'region', 'name': 'isle', 'number': 25},
                     {'kind': 'row', 'name': 'text/isle', 'table': '<%08X>' % TEXT, 'number': 33}]}
        t, notes = self.merge(game(), [('y', None, self.name_only('y', 0x99990003))], ids)
        self.assertEqual(len(t[NAMES].rows), 25)
        self.assertEqual(t[NAMES].rows[24][:2], (0x99990003, 33))
        self.assertEqual(t[TEXT].rows[32][1], b'y isle')
        self.assertEqual(len(t[TEXT].rows), 33)

    @needs_c
    def test_rows_by_name_that_break_a_rule_leave_their_table_out(self):
        row = {'<00000019>': '<99990009>', '<0000001A>': 'odd'}
        decl = [{'kind': 'row', 'name': 'text/isle', 'table': '<%08X>' % TEXT, 'number': 31}]
        cases = [
            ({'$name': 'nowhere'}, 'no row of this table its mod.json names without an id'),
            ({'$name': 'text/isle', '$id': 5}, 'a row with $name is a new row (no $id)'),
            ({'$name': 'text/isle', '<00000019>': '<%08X>' % game()[5].rows[3][0]}, 'its key is one of the table'),
            ({'$name': 7}, '$name is not a name'),
        ]
        for extra, why in cases:
            jsons = {'%08X' % TEXT: json.dumps({'patch': True, 'rows': [dict(row, **extra)]})}
            t, notes = self.merge(game(), [('n', None, jsons)], {'n': decl})
            self.has(notes, 'left out', 'is not used', why)
            self.assertEqual(len(t[TEXT].rows), 30, extra)
        # two rows with one name
        jsons = {'%08X' % TEXT: json.dumps({'patch': True, 'rows': [dict(row, **{'$name': 'text/isle'}),
                                                                    {'$name': 'text/isle', '<00000019>': '<9999000A>'}]})}
        _, notes = self.merge(game(), [('n', None, jsons)], {'n': decl})
        self.has(notes, 'left out', 'a second row with $name text/isle')
        # a whole table: rows by name only in tables of only some rows
        g = game()[5]
        whole = json.loads(json_of(g))
        whole['rows'][0]['$name'] = 'text/isle'
        _, notes = self.merge(game(), [('n', None, {'%08X' % TEXT: json.dumps(whole)})], {'n': decl})
        self.has(notes, 'left out', '$name is for rows of a new table without $id, or of a table of only some rows')
        # rows added, none by the declared name: said
        jsons = {'%08X' % TEXT: json.dumps({'patch': True, 'rows': [row]})}
        _, notes = self.merge(game(), [('n', None, jsons)], {'n': decl})
        self.has(notes, 'left out', 'its row "text/isle": no row of table %08X says "$name": "text/isle"' % TEXT)

    # ---- rows of a mod's own new tables: named by "$name" alone

    HEX = {'schema': [{'name': '<0000001B>', 'type': 9}, {'name': 'ZoneID', 'type': 1}, {'name': 'near', 'type': 2}]}

    def hexes(self, *rows, **more):
        return json.dumps(dict(self.HEX, table='SEG_TerminalZone@region:isle', rows=list(rows), **more))

    @needs_c
    def test_rows_of_a_new_table_by_name(self):
        ids = {'n': [{'kind': 'region', 'name': 'isle', 'number': 30},
                     {'kind': 'row', 'name': 'text/isle', 'table': '<%08X>' % TEXT, 'number': 31}]}
        hexes = self.hexes({'<0000001B>': 'h1', 'ZoneID': '@region:isle', 'near': '@row:hex/3'},
                           {'$name': 'hex/2', '<0000001B>': 'h2', 'ZoneID': 1, 'near': '@row:text/isle'},
                           {'$name': 'hex/3', '<0000001B>': 'h3', 'ZoneID': 1, 'near': '@row:hex/2'})
        # a table of only some rows of the same file points at them, read before the table itself (by file name)
        cond = json.dumps({'patch': True, 'rows': [{'$id': 5, '<00000013>': '@row:hex/3'}]})
        t, notes = self.merge(game(), [('n', None, {'A%07X' % 0: hexes, '%08X' % COND: cond,
                                                    '%08X' % TEXT: json.dumps({'patch': True, 'rows': [
                                                        {'$name': 'text/isle', '<00000019>': 'x', '<0000001A>': 'Isle'}]})})], ids)
        h = t[mm3(b'SEG_TerminalZone30')]
        self.assertEqual((h.base, [r[1:] for r in h.rows]), (1, [(30, 3), (1, 31), (1, 2)]), notes)
        self.assertEqual(t[COND].rows[4][1], 3)
        self.assertFalse([n for n in notes if 'left out' in n], notes)
        # the same table with its rows numbered by hand is the same table
        rows = json.loads(hexes)['rows']
        for i, r in enumerate(rows):
            r.pop('$name', None)
            r['$id'] = i + 1
            r['near'] = [3, 31, 2][i]
        t2, _ = self.merge(game(), [('n', None, {'A': self.hexes(*rows)})], ids)
        self.assertEqual(t2[mm3(b'SEG_TerminalZone30')].rows, h.rows)

    @needs_c
    def test_rows_of_a_new_table_that_break_a_rule(self):
        ids = {'n': [{'kind': 'region', 'name': 'isle', 'number': 30},
                     {'kind': 'row', 'name': 'text/isle', 'table': '<%08X>' % TEXT, 'number': 31}]}
        a, b = ({'<0000001B>': 'h%d' % i, 'ZoneID': 1, 'near': 0} for i in (1, 2))
        both = dict(b, **{'$name': 'hex/1'})
        for rows, why in (
                ((dict(a, **{'$name': 'hex/1'}), both), 'row 1: a second row with $name hex/1'),
                ((a, dict(b, **{'$id': 2})), 'row 1: a $id, where the rows before it have none'),
                ((dict(a, **{'$id': 1}), b), 'row 1: no $id'),
                ((dict(a, **{'$id': 1, '$name': 'hex/1'}), b), '$name is for rows of a new table without $id'),
                ((dict(a, **{'$name': 'text/isle'}),), '$name text/isle is a row of another table in its mod.json'),
                ((dict(a, **{'$name': 'x' * 96}),), '$name is not a name of 1 to 95 bytes')):
            t, notes = self.merge(game(), [('n', None, {'A': self.hexes(*rows)})], ids)
            self.has(notes, 'left out: n: its table A.json is not used', why)
            self.assertNotIn(mm3(b'SEG_TerminalZone30'), t)
        # one name in two of its tables: the second by file name is left out
        other = json.dumps(dict(self.HEX, table='Other', rows=[both]))
        t, notes = self.merge(game(), [('n', None, {'A': self.hexes(both), 'B': other})], ids)
        self.has(notes, 'its table B.json is not used', 'a second row with $name hex/1')
        self.assertIn(mm3(b'SEG_TerminalZone30'), t)
        # no $id in a table the game has: it would be a whole table in place of the game's
        g = game()[1]
        whole = json.loads(json_of(g, table='<%08X>' % g.name))
        for r in whole['rows']:
            del r['$id']
        t, notes = self.merge(game(), [('n', None, {'%08X' % g.name: json.dumps(whole)})], ids)
        self.has(notes, 'is not used', "rows without $id, in a table the game's file has")

    @needs_c
    def test_an_older_mods_added_rows_are_a_caveat(self):
        old = game()
        old[5].rows += [(0x9600, b'old 0'), (0x9601, b'old 1')]
        old[1].rows.append((0x9602, 1))
        _, notes = self.merge(game(), [('old', old, None)], {'n': []}, '--loose=old')
        self.has(notes, 'caveat: old: adds 3 rows by number, with no mod.json to name them', '%08X 22' % COND,
                 '%08X 31-32' % TEXT)
        # rows it adds with only a key have no number of its own, beside a whole copy's that do
        key_only = {'%08X' % COND: json.dumps({'patch': True, 'rows': [{'<00000012>': 'old_key'}]})}
        _, notes = self.merge(game(), [('old', None, key_only)], {'n': []}, '--loose=old')
        self.assertFalse([n for n in notes if 'by number' in n], notes)
        _, notes = self.merge(game(), [('old', old, key_only)], {'n': []}, '--loose=old')
        self.has(notes, 'adds 3 rows by number', '%08X 22,' % COND)
        for mods, loose in ((old, ()), (game(), ('--loose=old',))):   # with a mod.json; with no row added
            _, notes = self.merge(game(), [('old', mods, None)], {'n': []}, *loose)
            self.assertFalse([n for n in notes if 'by number' in n], notes)

    @needs_c
    def test_where_tables_end(self):
        # the game's place names end at 31; an older mod's whole copy adds two, a JSON mod three
        old = game()
        old[5].rows += [(0x9600, b'old 0'), (0x9601, b'old 1')]
        added = json.dumps({'patch': True, 'rows': [{'<00000019>': '<%08X>' % (0x9700 + i), '<0000001A>': 'j'}
                                                   for i in range(3)]})
        d = self.dir / 'ends'
        d.mkdir(exist_ok=True)
        (d / 'game.bdat').write_bytes(write_file(game()))
        (d / 'old.bdat').write_bytes(write_file(old))
        (d / 'j').mkdir(exist_ok=True)
        (d / 'j' / ('%08X.json' % TEXT)).write_text(added)

        def ends(*extra):
            r = subprocess.run(self.cmds['c'] + ['ends', str(d / 'game.bdat'), '%08X,%08X,12345678' % (TEXT, COND),
                                                  'old=%s' % (d / 'old.bdat'), 'j=%s' % (d / 'j' / ('%08X.json' % TEXT))]
                               + list(extra), capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
            return dict(x.split()[1:] for x in r.stdout.splitlines() if x.startswith('end '))
        self.assertEqual(ends(), {'%08X' % TEXT: '34', '%08X' % COND: '22', '12345678': '0'})
        self.assertEqual(ends('--declares=j:%08X' % TEXT)['%08X' % TEXT], '33')    # j's own rows are numbered
        self.assertEqual(ends('--declares=j:%08X' % TEXT, '--declares=old:%08X' % TEXT)['%08X' % TEXT], '31')
        # a copy with another base (or past every number a row can get) sets no end: as the merge, which takes no row of it
        for base in (5, 0xFFFFFFF0):
            odd = game()
            odd[5].base = base
            (d / 'old.bdat').write_bytes(write_file(odd))
            self.assertEqual(ends('--declares=j:%08X' % TEXT)['%08X' % TEXT], '31', base)

    def test_a_name_no_mod_json_declares_in_a_table_of_only_some_rows(self):
        jsons = {'%08X' % WEATHER: json.dumps({'patch': True, 'rows': [
            {'<00000014>': '<99990001>', '<8C44DF98>': '@region:nowhere'}]})}
        t, notes = self.merge(game(), [('n', None, jsons)], {'n': []})
        self.has(notes, 'left out', 'row 0 column <8C44DF98>', 'names @region:nowhere, which its mod.json does not')
        self.assertEqual(len(t[WEATHER].rows), 19)

    def test_a_new_table_two_mods_add_is_the_higher_ones(self):
        new = lambda v: Table(mm3(b'SEG_TerminalZone24'), [(0x1B, 9), (H_ZONE, 1)], [(0x99990002, v)])
        ids = {'x': [{'kind': 'region', 'name': 'r', 'number': 24}], 'y': [{'kind': 'region', 'name': 'r', 'number': 24}]}
        t, notes = self.merge(game(), [('x', None, {'a': json_of(new(1), table='SEG_TerminalZone@region:r')}),
                                       ('y', None, {'a': json_of(new(2), table='SEG_TerminalZone@region:r')})], ids)
        self.assertEqual(t[mm3(b'SEG_TerminalZone24')].rows[0][1], 1)
        self.has(notes, 'left out: y: its new table', "x's is")

    def test_a_binary_copy_with_new_tables_keeps_them_and_merges_the_rest(self):
        a = region_mod(b'a') + [Table(mm3(b'SEG_TerminalZone24'), [(0x1B, 9), (H_ZONE, 1)], [(0x99990002, 24)])]
        b = region_mod(b'b') + [Table(mm3(b'SEG_TerminalZone24'), [(0x1B, 9), (H_ZONE, 1)], [(0x99990003, 24)])]
        ids = {'a': ids_of(), 'b': ids_of(given=((26, 27), 0xC002, 0x8004, 33, 24))}
        t, notes = self.merge(game(), [('a', a, None), ('b', b, None)], ids)
        self.assertEqual(t[mm3(b'SEG_TerminalZone24')].rows[0][0], 0x99990002)
        self.assertEqual(t[mm3(b'SEG_TerminalZone26')].rows[0], (0x99990003, 26))   # renamed with its region

    def test_region_tables_moved_in_a_chain_keep_both(self):
        # its 24 goes to 25 and its 25 to 26: the table named 24 becomes 25 while the one named 25 becomes 26, whatever
        # order their names sort in (the region templates' names for 24 and 25 sort both ways)
        for tmpl in (b'SEG_TerminalZone', b'MNU_SegMapInfoZone', b'SEG_ProbeListZone', b'FLD_RegionSet'):
            m = game() + [Table(mm3(b'%s%d' % (tmpl, z)), [(0x1B, 9), (H_ZONE, 1)], [(0x99990000 + z, z)]) for z in (24, 25)]
            ids = {'c': [{'kind': 'region', 'name': 'x', 'local': 24, 'number': 25},
                         {'kind': 'region', 'name': 'y', 'local': 25, 'number': 26}]}
            t, notes = self.merge(game(), [('c', m, None)], ids)
            self.assertEqual(t[mm3(tmpl + b'25')].rows[0], (0x99990000 + 24, 25), (tmpl, notes))
            self.assertEqual(t[mm3(tmpl + b'26')].rows[0], (0x99990000 + 25, 26), (tmpl, notes))
            self.assertNotIn(mm3(tmpl + b'24'), t)
            self.assertFalse([n for n in notes if 'renamed with its region' in n], notes)

    # ---- what can't be moved: made visible

    def test_a_spare_game_row_two_mods_take_is_the_higher_ones_whole(self):
        a, b = region_mod(b'a', slot=3), region_mod(b'b', slot=3)
        b[4].rows[3] = (b[4].rows[3][0], 800, 24)
        ids = {'a': ids_of(), 'b': ids_of(given=((26, 27), 0xC002, 0x8004, 33, 24))}
        t, notes = self.merge(game(), [('a', a, None), ('b', b, None)], ids)
        self.assertEqual(t[SLOT].rows[3][1:], (700, 24))
        self.has(notes, 'left out: b: table F63C8049 row 4', 'a takes this row too')

    def test_a_value_two_mods_added_rows_share_is_a_caveat(self):
        g = game()
        a, b = game(), game()
        a[3].rows.append((0x1234, 2, 99))   # flag_index 99, not declared by either
        b[3].rows.append((0x5678, 2, 99))
        t, notes = self.merge(g, [('a', a, None), ('b', b, None)], {'a': [], 'b': []})
        self.has(notes, 'caveat: b: table FA12D19B column 2: a row it adds has 99', "as one of a's does")

    # ---- the Collectopedia: a mod region's page needs a collectible in each of the ten categories

    @staticmethod
    def collect_game():
        g = game()
        g.append(Table(0xF18610CA, [(0x21, 9), (0x8C44DF98, 1), (0x574B5FBE, 1)],
                       [(0xA000 + r, 2, 1 + r % 10) for r in range(300)]))                 # ITM_CollectList
        return g

    def test_a_mod_region_page_missing_categories_is_a_caveat(self):
        g = self.collect_game()
        m = [t.copy() for t in g]
        m[6].rows += [(0xAA00, 30, 1), (0xAA01, 30, 4)]     # rows 301-302: region 30, categories 1 and 4
        m[6].rows.append((0xAA02, 2, 5))                    # a continent's row: no page of its own to check
        _, notes = self.merge(g, [('m', m, None)], {'m': []})
        self.has(notes, "caveat: m: region 30's Collectopedia page has no collectible in categories 2, 3, 5, 6, 7, 8, "
                 "9, 10: the page shows a stray cell there")
        self.assertFalse([n for n in notes if 'region 2' in n], notes)

    def test_a_mod_region_page_with_every_category_is_quiet(self):
        g = self.collect_game()
        m = [t.copy() for t in g]
        m[6].rows += [(0xAA00 + c, 30, c) for c in range(1, 11)]   # rows 301-310: region 30, every category
        m[6].rows.append((0xAB00, 31, 7))                          # region 31: only category 7
        _, notes = self.merge(g, [('m', m, None)], {'m': []})
        self.assertFalse([n for n in notes if "region 30's" in n], notes)
        self.has(notes, "region 31's Collectopedia page has no collectible in categories 1, 2, 3, 4, 5, 6, 8, 9, 10")

    def test_a_mod_region_category_past_eight_is_a_caveat(self):
        g = self.collect_game()
        m = [t.copy() for t in g]
        m[6].rows += [(0xAA00 + c, 30, c) for c in range(1, 11)]   # rows 301-310: region 30, every category
        m[6].rows += [(0xAB00 + i, 30, 4) for i in range(8)]       # and 8 more in category 4: 9 there
        m[6].rows += [(0xAC00 + i, 30, 5) for i in range(7)]       # 8 in category 5: room for all
        _, notes = self.merge(g, [('m', m, None)], {'m': []})
        self.has(notes, "caveat: m: region 30's Collectopedia page has 9 collectibles in category 4: the page shows 8 of them")
        self.assertFalse([n for n in notes if 'in category 5' in n], notes)

    def test_a_moved_region_takes_its_collectibles_page_along(self):
        # ITM_CollectList zoneID and collepediareward zoneID hold a region: a moved region's rows follow it
        def with_collect(t, tag, zone):
            t.append(Table(0xF18610CA, [(0x21, 9), (0x8C44DF98, 1), (0x574B5FBE, 1)],
                           [(0xA000 + r, 2, 1 + r % 10) for r in range(300)] + [(mm3(b'%s gem' % tag), zone, 1)]))
            t.append(Table(0x8EDE4A54, [(0x2A, 9), (0x8C44DF98, 1)],
                           [(0xA800 + r, 2) for r in range(115)] + [(mm3(b'%s lucky' % tag), zone)]))
            return t
        g = with_collect(game(), b'game', 2)
        g[6].rows.pop()
        g[7].rows.pop()
        a, b = with_collect(region_mod(b'a'), b'a', 24), with_collect(region_mod(b'b'), b'b', 24)
        ids = {'a': ids_of(), 'b': ids_of(given=((26, 27), 0xC002, 0x8004, 33, 24))}
        t, notes = self.merge(g, [('a', a, None), ('b', b, None)], ids)
        gems = [r[1] for r in t[0xF18610CA].rows[300:]]
        lucky = [r[1] for r in t[0x8EDE4A54].rows[115:]]
        self.assertEqual(sorted(gems), [24, 26], (gems, notes))
        self.assertEqual(sorted(lucky), [24, 26], (lucky, notes))

    # ---- FrontierNav sites: a site's number is its FnetVeinList row; its location and probe list rows are appended

    @staticmethod
    def site_game(nloc=20):
        """The site tables as the game's: 110 sites (row 47 unused), nloc locations and their menu rows, 6 probe list
        rows, a hexagon table, map marks."""
        vein = Table(VEIN, [(0x21, 9), (V_LOC, 2), (V_SITE, 2), (V_LINK0, 1), (V_LINK1, 1), (V_LINK2, 1), (V_LINK3, 1)],
                     [(0xA000 + r, 0 if r == 47 else 100 + r, r, (r + 1) % 110, 0, 0, 0) for r in range(110)], base=0)
        loc = Table(LOCATIONS, [(0x22, 9), (L_ID, 2), (L_FLAG, 2), (L_SPOT, 1)],
                    [(0xA200 + r, r + 1, 6400 + r, r % 3) for r in range(nloc)])
        menu = Table(LOC_MENU, [(0x23, 9), (0x24, 2)], [(0xA300 + r, r) for r in range(nloc)])
        probe = Table(PROBES, [(0x25, 9), (P_SITE, 2), (0x26, 1)], [(0xA400 + r, r + 1, 0) for r in range(6)])
        hexes = Table(mm3(b'SEG_Terminal1501'), [(0x27, 9), (X_TYPE, 1), (X_SEG, 2), (X_LOC, 2)],
                      [(0xA500 + r, 1 + r % 2, r + 1, r + 1) for r in range(8)])
        marks = Table(MAPINFO, [(0x28, 9), (M_LOC, 3)], [(0xA600 + r, r + 1) for r in range(5)])
        other = Table(mm3(b'Some_OtherTable'), [(0x29, 9), (X_LOC, 2)], [(0xA700 + r, r) for r in range(5)])
        return [vein, loc, menu, probe, hexes, marks, other]

    @classmethod
    def site_mod(cls, tag, n=2):
        """A mod with n sites as its author writes them: vein rows 110.., location rows 21.. (ids = row ids), menu
        rows, probe list rows 7.., a probe hexagon each (and a normal hexagon whose segment id happens to be 7), map
        marks; each site linked to the game's site 1."""
        t = cls.site_game()
        vein, loc, menu, probe, hexes, marks, other = t
        other.rows.append((mm3(b'%s other' % tag), 21))       # a column named like a hexagon's, in another table
        for i in range(n):
            vein.rows.append((mm3(b'%s vein %d' % (tag, i)), 21 + i, 110 + i, 1, 0, 0, 0))
            loc.rows.append((mm3(b'%s loc %d' % (tag, i)), 21 + i, 0xC000 + i, 110 + i))
            menu.rows.append((mm3(b'%s menu %d' % (tag, i)), 900 + i))
            probe.rows.append((mm3(b'%s probe %d' % (tag, i)), 110 + i, 0))
            hexes.rows.append((mm3(b'%s hex %d' % (tag, i)), 1, 7 + i, 21 + i))
            marks.rows.append((mm3(b'%s mark %d' % (tag, i)), 21 + i))
        hexes.rows.append((mm3(b'%s normal hex' % tag), 2, 7, 0))
        r = list(vein.rows[1]); r[4] = 110; vein.rows[1] = tuple(r)      # the game's site 1 links to its first
        return t

    @staticmethod
    def site_ids(n=2, sites=None, locs=None, probes=None):
        out = []
        for i in range(n):
            out.append({'kind': 'site', 'name': 'fn/%d' % i, 'local': 110 + i, 'number': (sites or [110, 111])[i]})
            out.append({'kind': 'row', 'name': 'loc/%d' % i, 'table': '<%08X>' % LOCATIONS, 'local': 21 + i,
                        'number': (locs or [21, 22])[i]})
            out.append({'kind': 'row', 'name': 'probe/%d' % i, 'table': '<%08X>' % PROBES, 'local': 7 + i,
                        'number': (probes or [7, 8])[i]})
        return out

    def test_two_site_mods_with_the_same_numbers_get_sites_of_their_own(self):
        a, b = self.site_mod(b'a'), self.site_mod(b'b')
        ids = {'a': self.site_ids(), 'b': self.site_ids(sites=[112, 113], locs=[23, 24], probes=[9, 10])}
        t, notes = self.merge(self.site_game(), [('a', a, None), ('b', b, None)], ids)
        vein, loc, menu, probe = t[VEIN], t[LOCATIONS], t[LOC_MENU], t[PROBES]
        hexes, marks = t[mm3(b'SEG_Terminal1501')], t[MAPINFO]
        self.assertEqual(len(vein.rows), 114)
        self.assertEqual([r[1:3] for r in vein.rows[110:]], [(21, 110), (22, 111), (23, 112), (24, 113)])
        # both linked their first site to the game's site 1 in its first free link: both links kept
        self.assertEqual(vein.rows[1][3:7], (2, 110, 112, 0))
        self.assertFalse([n for n in notes if 'left out' in n], notes)
        self.assertEqual([r[1:] for r in loc.rows[20:]], [(21, 0xC000, 110), (22, 0xC001, 111),
                                                          (23, 0xC000, 112), (24, 0xC001, 113)])
        self.assertEqual([r[1] for r in menu.rows[20:]], [900, 901, 900, 901])   # the menu rows went with them
        self.assertEqual([r[1] for r in probe.rows[6:]], [110, 111, 112, 113])
        # probe hexagons follow their probe rows and locations; a normal hexagon's segment id 7 is not a probe row's
        self.assertEqual(sorted(r[1:] for r in hexes.rows[8:]),
                         [(1, 7, 21), (1, 8, 22), (1, 9, 23), (1, 10, 24), (2, 7, 0), (2, 7, 0)])
        self.assertEqual(sorted(r[1] for r in marks.rows[5:]), [21, 22, 23, 24])
        # a table outside the hexagon tables keeps its value, though its column has the hexagons' name
        self.assertEqual(sorted(r[1] for r in t[mm3(b'Some_OtherTable')].rows[5:]), [21, 21])

    def test_plain_mods_links_merge_as_usual_whether_or_not_one_adds_a_table(self):
        # mods with no mod.json: their edits to a game site's links are row edits like any other, the higher mod's
        # cell used, also when one of them adds a table (only declared sites get their links joined)
        def plain(link, extra):
            t = self.site_game()
            r = list(t[0].rows[1]); r[4] = link; t[0].rows[1] = tuple(r)
            return t + ([Table(mm3(b'Mod_OwnTable'), [(0x2A, 9), (0x2B, 1)], [(0xA800, 1)])] if extra else [])
        for extra in (0, 1):
            t, notes = self.merge(self.site_game(), [('a', plain(50, extra), None), ('b', plain(60, 0), None)],
                                  {'a': [], 'b': []})
            self.assertEqual(t[VEIN].rows[1][3:7], (2, 50, 0, 0), (extra, notes))

    def test_a_site_gap_of_a_mod_that_is_off_has_no_location(self):
        b = self.site_mod(b'b', n=1)
        ids = {'b': self.site_ids(n=1, sites=[112], locs=[21], probes=[7])}
        t, notes = self.merge(self.site_game(), [('b', b, None)], ids)
        vein = t[VEIN]
        self.assertEqual(len(vein.rows), 113)
        self.assertEqual([r[1:3] for r in vein.rows[110:112]], [(0, 110), (0, 111)])   # gaps: no location
        self.assertEqual(vein.rows[112][1:3], (21, 112))
        self.assertEqual(len({r[0] for r in vein.rows}), 113)

    def test_a_location_gap_is_a_copy_of_the_unused_camp_slot(self):
        g = self.site_game(nloc=420)
        m = self.site_game(nloc=420)
        m[1].rows.append((mm3(b'm loc'), 422, 0xC000, 0))
        m[2].rows.append((mm3(b'm menu'), 77))
        ids = {'m': [{'kind': 'row', 'name': 'loc', 'table': '<%08X>' % LOCATIONS, 'local': 421, 'number': 422}]}
        t, notes = self.merge(g, [('m', m, None)], ids)
        loc, menu = t[LOCATIONS], t[LOC_MENU]
        self.assertEqual(len(loc.rows), 422)
        # the gap: CAMP_1501_10's place, not the last row, with its own id (row id 421)
        self.assertEqual(loc.rows[420][1:], (421,) + g[1].rows[399][2:])
        self.assertEqual(menu.rows[420][1:], g[2].rows[399][1:])
        self.assertEqual(loc.rows[421][1:], (422, 0xC000, 0))
        self.assertEqual(menu.rows[421][1], 77)

    def test_a_site_number_among_the_games_rows_is_refused(self):
        m = self.site_mod(b'm', n=1)
        ids = {'m': [{'kind': 'site', 'name': 'fn/0', 'local': 47, 'number': 110}]}
        _, notes = self.merge(self.site_game(), [('m', m, None)], ids)
        self.has(notes, 'left out: m', 'its site "fn/0" (row 47 of table F63C8049): not a row it adds there')

    # ---- a new location's label, made of the mod and the name ("@label:<name>")

    # What the label of a name is, fixed for good: a mod's saves and other mods never see it, but its boxes, its rows
    # and the builds it runs on must all say the same. A change here is a mistake.
    LABELS = {('ashen-shoal', 'loc/shore'): ('L_IKSE2OCFRUBYH', 0xC7FB6CF4),
              ('ashen-shoal', 'loc/north'): ('L_LWPRMSM6TO64N', 0x149D35F6),
              ('second-shoal', 'loc/shore'): ('L_KY26TBSCUNPMW', 0x557EA4E7),
              ('a', 'b'): ('L_OMIGDDECGRT3B', 0xD10C4EE7)}

    @staticmethod
    def places():
        return [Table(LOCATIONS, [(mm3(b'ID'), 9), (H_NAME, 7), (L_ID, 2)],
                      [(mm3(b'FLD_ZONE01_%02d' % r), b'FLD_ZONE01_%02d' % r, r) for r in range(1, 6)])]

    @staticmethod
    def loc(name, number, **more):
        return dict({'kind': 'row', 'name': name, 'local': number, 'number': number, 'table': '<D12FB959>'}, **more)

    @staticmethod
    def rows(*names, **cells):
        return json.dumps({'patch': True, 'rows': [
            dict({'ID': '@label:' + n, 'name': '@label:' + n, '<9759C6FA>': '@row:' + n}, **cells) for n in names]})

    def test_the_labels_never_change(self):
        for (mod, name), (label, key) in self.LABELS.items():
            self.assertEqual((label_of(mod, name), mm3(label_of(mod, name).encode())), (label, key))
            t, notes = self.merge(self.places(), [(mod, None, {'FLD_Location': self.rows(name)})],
                                  {mod: [self.loc(name, 6)]})
            self.assertEqual(t[LOCATIONS].rows[5:], [(key, label.encode(), 6)], notes)

    def test_the_same_name_in_two_mods_is_two_locations(self):
        js = {'FLD_Location': self.rows('loc/shore')}
        t, notes = self.merge(self.places(), [('ashen-shoal', None, js), ('second-shoal', None, js)],
                              {'ashen-shoal': [self.loc('loc/shore', 6)],
                               'second-shoal': [dict(self.loc('loc/shore', 7), local=6)]})
        self.assertFalse([n for n in notes if n.startswith('left out')], notes)
        self.assertEqual(t[LOCATIONS].rows[5:], [(0xC7FB6CF4, b'L_IKSE2OCFRUBYH', 6),
                                                 (0x557EA4E7, b'L_KY26TBSCUNPMW', 7)])

    def test_a_location_row_by_name_alone(self):
        # as docs/mod-ids.md has it: "$name" on the row, no number in mod.json or the row
        named = lambda n: json.dumps({'patch': True,
                                      'rows': [{'$name': n, 'ID': '@label:' + n, 'name': '@label:' + n}]})
        ids = lambda n: [{'kind': 'row', 'name': 'loc/shore', 'table': '<D12FB959>', 'number': n}]
        t, notes = self.merge(self.places(), [('ashen-shoal', None, {'FLD_Location': named('loc/shore')}),
                                              ('second-shoal', None, {'FLD_Location': named('loc/shore')})],
                              {'ashen-shoal': ids(6), 'second-shoal': ids(7)})
        self.assertFalse([n for n in notes if n.startswith('left out')], notes)
        self.assertEqual(t[LOCATIONS].rows[5:], [(0xC7FB6CF4, b'L_IKSE2OCFRUBYH', 6),
                                                 (0x557EA4E7, b'L_KY26TBSCUNPMW', 7)])

    def test_game_labels_and_labels_by_hand_stay_as_they_are(self):
        js = json.dumps({'patch': True, 'rows': [{'ID': 'FLD_ZONE01_02', '<9759C6FA>': 9},
                                                 {'ID': 'my_place', 'name': 'my_place', '<9759C6FA>': 6}]})
        t, _ = self.merge(self.places(), [('a', None, {'FLD_Location': js})], {'a': [self.loc('p', 6)]})
        self.assertEqual(t[LOCATIONS].rows[1], (mm3(b'FLD_ZONE01_02'), b'FLD_ZONE01_02', 9))
        self.assertEqual(t[LOCATIONS].rows[5:], [(mm3(b'my_place'), b'my_place', 6)])

    def test_a_label_with_the_key_of_a_row_the_table_has_is_refused(self):
        # (made here: a game row under the key the label has; 1 in 9 million names)
        game = self.places()
        game[0].rows[2] = (0xC7FB6CF4, b'FLD_ZONE01_03', 3)
        t, notes = self.merge(game, [('ashen-shoal', None, {'FLD_Location': self.rows('loc/shore')})],
                              {'ashen-shoal': [self.loc('loc/shore', 6)]})
        self.has(notes, 'left out: ashen-shoal:', "@label:loc/shore: its label's key is that of a location the table has "
                 '(row 3)')
        self.assertEqual(t[LOCATIONS].rows[2], (0xC7FB6CF4, b'FLD_ZONE01_03', 3))

    def test_a_label_that_cant_be_used_says_why(self):
        ok = {'a': [self.loc('p', 6)]}
        whole = json.dumps({'schema': [{'name': 'ID', 'type': 9}, {'name': 'name', 'type': 7},
                                       {'name': '<9759C6FA>', 'type': 2}],
                            'rows': [{'$id': 1, 'ID': '@label:p', 'name': '@label:p', '<9759C6FA>': 1}]})
        text = Table(TEXT, [(mm3(b'ID'), 9), (H_NAME, 7)], [(1, b'one')])
        here = '"@label:" is for rows put on FLD_Location'
        same = "a location's ID and name are the same"
        row = lambda **c: json.dumps({'patch': True, 'rows': [dict({'<9759C6FA>': 6}, **c)]})
        for stem, js, ids, why in (
                ('FLD_Location', row(ID='@label:p', name='p'), ok, same),
                ('FLD_Location', row(ID='p', name='@label:p'), ok, same),
                ('FLD_Location', row(ID='@label:p'), ok, same),
                ('FLD_Location', row(name='@label:p', **{'$id': 5}), ok, same),
                ('FLD_Location', self.rows('q'), ok, '@label:q, which is not a location'),
                ('FLD_Location', self.rows('p'), {'a': [self.loc('p', 6, label_taken=True)]},
                 "its label's key is another mod's location's too"),
                ('FLD_Location', self.rows('p'), {'a': [self.loc('p', 6, table='SEG_ProbeList')]},
                 '@label:p, which is not a location'),
                ('FLD_Location', whole, ok, here),
                ('F05B0D47', json.dumps({'patch': True, 'rows': [{'ID': 'x', 'name': '@label:p'}]}), ok, here),
                ('F05B0D47', json.dumps({'patch': True, 'rows': [{'ID': '@label:p', 'name': 'x'}]}), ok, here)):
            t, notes = self.merge(self.places() + [text.copy()], [('a', None, {stem: js})], ids)
            self.has(notes, 'left out: a:', why)
            self.assertEqual((len(t[LOCATIONS].rows), len(t[TEXT].rows)), (5, 1))

    def test_a_location_names_the_same_place_in_every_language(self):
        # the label is in the one location table; each language's text row is found by the number the cell names
        js = {'FLD_Location': self.rows('loc/shore', **{'<9026360D>': '@row:name/shore'})}
        game = self.places()
        game[0].cols.append((0x9026360D, 2))
        game[0].rows = [r + (1,) for r in game[0].rows]
        ids = {'ashen-shoal': [self.loc('loc/shore', 6),
                               {'kind': 'row', 'name': 'name/shore', 'local': 2, 'number': 3, 'table': '<F05B0D47>'}]}
        t, _ = self.merge(game, [('ashen-shoal', None, js)], ids)
        self.assertEqual(t[LOCATIONS].rows[5], (0xC7FB6CF4, b'L_IKSE2OCFRUBYH', 6, 3))
        for lang in (b'us', b'gb', b'fr', b'it', b'ge', b'sp', b'jp', b'kr', b'cn'):
            t, _ = self.merge([Table(TEXT, [(mm3(b'ID'), 9), (H_NAME, 7)], [(1, b'one ' + lang)])],
                              [('ashen-shoal', None, {'F05B0D47': json.dumps({'patch': True, 'rows': [
                                  {'ID': 'shore_name', 'name': 'Shore ' + lang.decode()}]})})], ids)
            self.assertEqual(t[TEXT].rows[3 - t[TEXT].base], (mm3(b'shore_name'), b'Shore ' + lang))

    @needs_c
    def test_a_site_and_its_location_by_name_get_their_own_numbers(self):
        # the rows say "$name" and leave out the columns that hold their own number: the merge writes it there
        k = '<%08X>'
        def jsons(menu):
            out = {'%08X' % VEIN: json.dumps({'patch': True, 'rows': [
                       {'$name': 'fn/0', k % 0x21: k % 0xB000, k % V_LOC: '@row:loc/0', k % V_LINK0: 1}]}),
                   '%08X' % LOCATIONS: json.dumps({'patch': True, 'rows': [
                       {'$name': 'loc/0', k % 0x22: k % 0xB001, k % L_FLAG: 0xC000, k % L_SPOT: '@site:fn/0'}]})}
            if menu is not None:
                out['%08X' % LOC_MENU] = json.dumps({'patch': True, 'rows': [dict(menu, **{k % 0x23: k % 0xB002,
                                                                                          k % 0x24: 77})]})
            return out
        ids = {'m': [{'kind': 'site', 'name': 'fn/0', 'number': 112},
                     {'kind': 'row', 'name': 'loc/0', 'table': k % LOCATIONS, 'number': 22}]}
        t, notes = self.merge(self.site_game(), [('m', None, jsons({'$name': 'loc/0'}))], ids)
        self.assertEqual(t[VEIN].rows[112][:4], (0xB000, 22, 112, 1))
        self.assertEqual(t[LOCATIONS].rows[21], (0xB001, 22, 0xC000, 112))
        self.assertEqual(t[LOC_MENU].rows[21], (0xB002, 77))
        self.assertFalse([n for n in notes if 'left out' in n or 'caveat' in n], notes)
        # a menu row added without the location's name: said (the location keeps its place)
        t, notes = self.merge(self.site_game(), [('m', None, jsons({}))], ids)
        self.assertEqual(t[LOCATIONS].rows[21], (0xB001, 22, 0xC000, 112))
        self.has(notes, 'left out: m', 'no row of table %08X says "$name": "loc/0" (it has none there)' % LOC_MENU)

    @needs_c
    def test_named_rows_beside_edited_and_plain_added_rows(self):
        # one table: a game row edited, a row added without a name, and three rows by name with numbers not in order
        rows = [{'$id': game()[5].base + 2, '<0000001A>': 'edited'},
                {'<00000019>': '<99990010>', '<0000001A>': 'plain'}]
        rows += [{'$name': 'text/%d' % i, '<00000019>': '<%08X>' % (0x99990020 + i), '<0000001A>': 'n%d' % i}
                 for i in range(3)]
        ids = {'n': [{'kind': 'row', 'name': 'text/%d' % i, 'table': '<%08X>' % TEXT, 'number': num}
                     for i, num in enumerate((33, 31, 32))]}
        t, notes = self.merge(game(), [('n', None, {'%08X' % TEXT: json.dumps({'patch': True, 'rows': rows})})], ids)
        text = t[TEXT]
        self.assertEqual(text.rows[2][1], b'edited')
        by_key = {r[0]: (i, r[1]) for i, r in enumerate(text.rows)}
        self.assertEqual([by_key[0x99990020 + i] for i in range(3)], [(32, b'n0'), (30, b'n1'), (31, b'n2')])
        self.assertIn(0x99990010, by_key)
        self.assertNotIn(by_key[0x99990010][0], (30, 31, 32))
        self.assertFalse([n for n in notes if 'left out' in n], notes)

    @needs_c
    def test_a_name_with_an_id_of_its_own_is_not_one_by_name(self):
        decl = [{'kind': 'row', 'name': 'text/isle', 'table': '<%08X>' % TEXT, 'local': 30, 'number': 31}]
        jsons = {'%08X' % TEXT: json.dumps({'patch': True, 'rows': [
            {'$name': 'text/isle', '<00000019>': '<99990009>', '<0000001A>': 'odd'}]})}
        _, notes = self.merge(game(), [('n', None, jsons)], {'n': decl})
        self.has(notes, 'left out', 'no row of this table its mod.json names without an id')

    # ---- C and the reference agree

    @unittest.skipUnless(len(engines()) == 2, 'needs both clang and XCX_BDAT_MERGE_PY')
    def test_c_and_script_agree(self):
        rnd = random.Random(7)
        for case in range(40):
            mods, ids = [], {}
            n = rnd.randint(1, 3)
            for k in range(n):
                name = 'm%d' % k
                regs = tuple(rnd.choice((24, 25, 26)) + i for i in range(rnd.randint(1, 2)))
                kw = dict(regions=regs, flag=rnd.choice((0xC000, 0xC004)), reward=rnd.choice((0x8000, 0x8010)),
                          text0=rnd.choice((31, 33)), cond0=rnd.choice((22, 23)),
                          slot=rnd.choice((None, 2, 5)))
                t = region_mod(name.encode(), **kw)
                if rnd.random() < 0.5:
                    t.append(Table(mm3(b'SEG_TerminalZone%d' % regs[0]), [(0x1B, 9), (H_ZONE, 1)], [(rnd.randint(1, 9), regs[0])]))
                shift = 4 * k * rnd.randint(0, 1)
                given = (tuple(r + shift for r in regs), kw['flag'] + shift, kw['reward'] + shift,
                         kw['text0'] + shift, kw['cond0'] + shift)
                mods.append((name, t, None))
                ids[name] = ids_of(regs, kw['flag'], kw['reward'], kw['text0'], kw['cond0'], given)
            outs = [self.run_merge(self.cmds[e], game(), mods, ids, tag='%s%d' % (e, case)) for e in ('c', 'py')]
            self.assertEqual(outs[0][1], outs[1][1], 'case %d notes' % case)
            self.assertEqual(outs[0][0], outs[1][0], 'case %d bytes' % case)
        for case in range(30):          # FrontierNav sites: numbers, gaps, locations and probe rows moved
            mods, ids, used = [], {}, set()
            for k in range(rnd.randint(1, 3)):
                name = 's%d' % k
                n = rnd.randint(1, 2)
                sites = [rnd.choice([s for s in range(110, 118) if s not in used]) for _ in range(n)]
                if len(set(sites)) < n:
                    sites = sites[:1]
                    n = 1
                used.update(sites)
                locs = [21 + 2 * k + i for i in range(n)] if rnd.random() < 0.5 else [21 + i for i in range(n)]
                probes = [7 + 2 * k + i for i in range(n)]
                mods.append((name, self.site_mod(name.encode(), n), None))
                ids[name] = self.site_ids(n, sites + [0], locs + [0], probes + [0])[:3 * n]
                if rnd.random() < 0.3:                    # a mod that is off: its numbers leave gaps
                    mods.pop()
            if not mods:
                continue
            outs = [self.run_merge(self.cmds[e], self.site_game(), mods, ids, tag='%ss%d' % (e, case))
                    for e in ('c', 'py')]
            self.assertEqual(outs[0][1], outs[1][1], 'site case %d notes' % case)
            self.assertEqual(outs[0][0], outs[1][0], 'site case %d bytes' % case)


if __name__ == '__main__':
    unittest.main()
