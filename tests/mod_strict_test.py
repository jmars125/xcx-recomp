"""runtime/mod_strict.c: a mod with a mod.json that numbers something it adds is left out (docs/mod-ids.md, "Only names
for what a mod adds"). The mods and the game's tables are made up; tests/mod_strict_check.c runs the real check on them.

    python tests/mod_strict_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tests'))
sys.path.insert(0, str(ROOT / 'tools'))
import file_patch  # noqa: E402
from bdat_merge_test import Table, clang, mm3, write_file  # noqa: E402

LOCATIONS, PLACE_NAMES, REWARDS = 0xD12FB959, 0xF05B0D47, 0xFA12D19B
REGION = {'table': 'SEG_TerminalZone@region:isle',
          'schema': [{'name': 'ID', 'type': 9}, {'name': 'flg_open', 'type': 2}, {'name': '<5BF33ED8>', 'type': 1},
                     {'name': '<70BAC821>', 'type': 2}]}


def game():
    """The game's tables the rules ask for, with rows of made-up values: 23 regions, 21 name conditions, 110 sites."""
    h = lambda s: mm3(s.encode())
    return [
        Table(h('FLD_FieldNameList'), [(h('ID'), 9), (h('name'), 2), (h('nameCondition'), 2), (h('flg'), 2), (h('zoneNo'), 2)],
              [(0x1000 + i, 1 + i, 1, 6144 + i, 1501) for i in range(23)]),
        Table(h('FLD_NameCondition'), [(h('ID'), 9), (h('a'), 2)], [(0x2000 + i, i) for i in range(21)]),
        Table(h('FnetVeinList'), [(h('ID'), 9), (0xBF16FE7D, 1), (0x3791D641, 1)], [(0x3000 + i, i, 0) for i in range(110)],
              base=0),
        Table(h('FLD_WeatherRefer'), [(h('ID'), 9), (h('zoneID'), 2)], [(0x4000 + i, r) for i, r in enumerate((1, 2, 80, 100))]),
        Table(h('SHP_Prices'), [(h('ID'), 9), (h('Price'), 3), (h('reward'), 2)], [(0x5000 + i, 100, 0) for i in range(4)]),
        Table(h('CHR_EnList'), [(h('ID'), 9), (h('ZoneID'), 1)], [(0x6000 + i, 2) for i in range(10)], base=0),
        Table(REWARDS, [(h('ID'), 9), (h('zone'), 1), (0x91C93FAD, 2)], [(0x7000 + i, 2, 1 + i) for i in range(4)]),
    ]


def text():
    return [Table(PLACE_NAMES, [(0x8C7DD24D, 9), (mm3(b'name'), 7)], [(0x8000 + i, b'a place') for i in range(30)])]


def patch(*rows):
    return {'patch': True, 'rows': list(rows)}


def raster(*cells):
    """A region map with the game's regions, and cells (index, region) changed."""
    b = bytearray(b'zatr' + bytes(28) + bytes([2, 3, 11, 19] * 1000))
    for i, v in cells:
        b[32 + i] = v
    return bytes(b)


def zones(rows=31, last=100):
    """A zone table: rows of 1620 bytes that start with their region."""
    b = bytearray(b'SPT ' + struct.pack('<3I', 1, 1, 0) + b'WIFO' + struct.pack('<HHII', 6, rows, 16 + 1620 * rows, 0))
    for i in range(rows):
        b += struct.pack('<I', last if i == rows - 1 else i % 24) + bytes(1616)
    return bytes(b)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class ModStrict(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.build = tempfile.TemporaryDirectory()
        b, rt = Path(cls.build.name), ROOT / 'runtime'
        plat = 'win32' if os.name == 'nt' else 'linux'
        libs = ['-lwinmm', '-lbcrypt'] if os.name == 'nt' else ['-lpthread', '-lm', '-ldl']
        stub = []
        if os.name != 'nt':   # linux.c's one SDL call, without an SDL3 package
            (b / 'sdl/SDL3').mkdir(parents=True)
            (b / 'sdl/SDL3/SDL_clipboard.h').write_text('#include <stdbool.h>\nbool SDL_SetClipboardText(const char *t);\n')
            (b / 'sdl/stub.c').write_text('#include <SDL3/SDL_clipboard.h>\n'
                                          'bool SDL_SetClipboardText(const char *t) { (void)t; return false; }\n')
            stub = ['-I%s' % (b / 'sdl'), str(b / 'sdl/stub.c')]
        cls.exe = b / ('mod_strict_check' + ('.exe' if os.name == 'nt' else ''))
        subprocess.run([clang(), '-std=gnu11', '-O1', '-Wall', '-I%s' % rt, '-I%s' % (rt / 'platform'), *stub,
                        str(ROOT / 'tests/mod_strict_check.c'),
                        *(str(rt / f) for f in ('mod_strict.c', 'mod_state.c', 'mod_ids.c', 'bdat_merge.c', 'gimk_merge.c',
                                                'platform/common.c', 'platform/%s.c' % plat)),
                        *libs, '-o', str(cls.exe)], check=True)
        cls.game = b / 'game'
        (cls.game / 'bdat/us').mkdir(parents=True)
        (cls.game / 'bdat/common.bdat').write_bytes(write_file(game()))
        (cls.game / 'bdat/us/common_ms.bdat').write_bytes(write_file(text()))

    @classmethod
    def tearDownClass(cls):
        cls.build.cleanup()

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.mods = Path(tmp.name)

    def look(self, files, manifest='{"id": "m"}', mounted=True):
        """A mod of these files ({path in romfs: bytes, text or a JSON object}) checked:
        (left out, why, ask again later, how many game files were read)."""
        d = self.mods / ('m%d' % len(list(self.mods.iterdir())))
        d.mkdir()
        if manifest is not None:
            (d / 'mod.json').write_text(manifest if isinstance(manifest, str) else json.dumps(manifest))
        for rel, data in files.items():
            p = d / 'romfs' / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data if isinstance(data, bytes) else (data if isinstance(data, str) else json.dumps(data)).encode())
        env = dict(os.environ, XCX_MOD_DIR=str(self.mods))
        env.pop('XCX_TEST_GAME', None)
        if mounted:
            env['XCX_TEST_GAME'] = str(self.game)
        r = subprocess.run([str(self.exe), d.name], capture_output=True, text=True, env=env, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        lines = r.stdout.splitlines()
        f = next(x for x in lines if x.startswith('mod ')).split(' ', 4)
        self.said = [x for x in lines if x.startswith('log ')]
        return f[2] == '1', f[4] if len(f) > 4 else '', f[3] == '1', int(lines[-1].split()[1])

    def refused(self, files, *parts, manifest='{"id": "m"}'):
        bad, why, _, _ = self.look(files, manifest)
        self.assertTrue(bad, 'loaded: %s' % files)
        for p in parts:
            self.assertIn(p, why)
        # the same files without a mod.json: an older mod, never left out
        self.assertFalse(self.look(files, None)[0])

    def loads(self, files, manifest='{"id": "m"}'):
        bad, why, _, reads = self.look(files, manifest)
        self.assertFalse(bad, why)
        return reads

    # ---- mod.json

    def test_numbers_in_mod_json(self):
        cases = [
            ({'regions': [{'name': 'isle', 'id': 24}]}, 'region "isle": leave "id" out'),
            ({'regions': [24]}, 'region 24 has a number and no name'),
            ({'regions': [20]}, '"game": 20'),
            ({'regions': [{'name': 'harbor', 'id': 20}]}, 'region "harbor": write "game": 20 instead of "id"'),
            ({'flags': [{'name': 'a', 'type': 1}, {'name': 'b', 'type': 1, 'id': 49153}]}, 'flag "b": leave "id" out'),
            ({'rewards': [{'name': 'r', 'index': 32768}]}, 'reward "r": leave "index" out'),
            ({'rows': [{'table': 'FLD_NameCondition', 'name': 'c', 'id': 22}]}, 'row "c": leave "id" out'),
            ({'rows': [{'table': 'FLD_NameCondition', 'name': 'c', 'refs': ['FLD_FieldNameList.nameCondition']}]},
             'row "c": leave "refs" out'),
            ({'sites': [{'name': 's', 'id': 110}]}, 'site "s": leave "id" out'),
        ]
        for m, why in cases:
            bad, said, _, _ = self.look({}, dict(m, id='m'))
            self.assertTrue(bad, m)
            self.assertTrue(said.startswith('mod.json: '), said)
            self.assertIn(why, said)

    def test_a_look_at_mod_json_says_nothing_in_the_log(self):
        # the hand-out and the mod state read the file too, and say what they leave out
        self.loads({}, {'id': 'm', 'flags': [{'name': 'a', 'type': 1}, {'name': 'a', 'type': 1}]})
        self.assertEqual(self.said, [])

    def test_a_mod_json_that_cannot_be_read_is_still_one(self):
        self.assertTrue(self.look({'zone/zone0001.atr': raster((5, 30))}, '')[0])
        self.assertFalse(self.look({'zone/zone0001.atr': raster((5, 19))}, '')[0])

    def test_a_long_path_keeps_the_fix(self):
        _, why, _, _ = self.look({'bdat/%s/%s.json' % ('d' * 60, 'T' * 60): {'table': 'SEG_TerminalZone24', 'schema': [],
                                                                          'rows': []}})
        self.assertTrue(why.startswith('romfs/...'), why)
        self.assertIn('write "table": "SEG_TerminalZone@region:<name>"', why)

    def test_names_in_mod_json(self):
        self.loads({}, {'id': 'm', 'version': '1', 'requires': [], 'features': ['x'],
                        'regions': [{'name': 'isle', 'after': 'primordia'}, {'name': 'harbor', 'game': 20}],
                        'flags': [{'name': 'a', 'type': 1}], 'rewards': [{'name': 'r'}],
                        'rows': [{'table': 'FLD_NameCondition', 'name': 'c'}], 'sites': [{'name': 's'}]})

    # ---- data tables

    def test_a_names_only_region_mod_loads_without_reading_the_game(self):
        reads = self.loads({
            'bdat/common/FLD_FieldNameList.json': patch({'$name': 'isle', 'ID': 'isle', 'name': '@row:name', 'zoneNo': 1501,
                                                         'nameCondition': '@row:cond', 'flg': '@flag:seen'}),
            'bdat/common/FLD_WeatherRefer.json': patch({'ID': 'isle_w', 'zoneID': '@region:isle'}),
            'bdat/common/SEG_TerminalZone-isle.json': dict(REGION, rows=[
                {'$name': 'hex/1', 'ID': 'h1', 'flg_open': '@flag:hex', '<5BF33ED8>': 0, '<70BAC821>': 0},
                {'ID': 'h2', 'flg_open': 0, '<5BF33ED8>': 0, '<70BAC821>': 0}]),
            'bdat/us/common_ms/F05B0D47.json': patch({'$name': 'name', '<8C7DD24D>': 'isle_name', 'name': 'Isle'}),
            'zone/zone0001/isle.json': {'runs': [[1, 2, 3, '@region:isle'], [1, 9, 1, 19]]},
            'gimmick/1501/arrangement_enemypopdata/e.json': {'groups': [{'enemies': [['@row:en', 100]]}]},
        }, {'id': 'm', 'regions': [{'name': 'isle'}]})
        self.assertEqual(reads, 0)

    def test_numbers_in_known_columns(self):
        cases = [
            ('FLD_WeatherRefer', {'zoneID': 24}, 'row 0, zoneID: region 24 by number; write "@region:<name>"'),
            ('CHR_EnList', {'ZoneID': 255}, 'region 255 by number'),
            ('FLD_FieldNameList', {'flg': 0xC000}, 'flg: flag 49152 by number; write "@flag:<name>"'),
            ('FLD_FieldNameList', {'flg': 0xFE18}, 'flag 65048 by number'),
            ('FLD_FieldNameList', {'nameCondition': 22}, 'added row 22 by number; write "@row:<name>"'),
            ('FLD_FieldNameList', {'name': 31}, 'added row 31 by number'),
            ('FnetVeinList', {'<3791D641>': 110}, 'FrontierNav site 110 by number; write "@site:<name>"'),
            ('FA12D19B', {'<91C93FAD>': 0x8000}, 'reward 32768 by number; write "@reward:<name>"'),
        ]
        for table, cells, why in cases:
            self.refused({'bdat/common/%s.json' % table: patch(dict({'ID': 'new_one'}, **cells))},
                         'romfs/bdat/common/%s.json: ' % table, why)

    def test_numbers_of_the_games_things_in_the_same_columns(self):
        self.loads({
            'bdat/common/FLD_WeatherRefer.json': patch({'ID': 'a', 'zoneID': 2}, {'ID': 'b', 'zoneID': 80},
                                                       {'ID': 'c', 'zoneID': 100}, {'ID': 'd', 'zoneID': 1501}),
            'bdat/common/FLD_FieldNameList.json': patch({'$id': 2, 'nameCondition': 21, 'name': 30, 'flg': 6145},
                                                        {'$id': 3, 'flg': 0xFFFF}),
            'bdat/common/FnetVeinList.json': patch({'$id': 109, '<3791D641>': 108}),
            'bdat/common/FA12D19B.json': patch({'$id': 1, '<91C93FAD>': 300}),
            # how far the story is, in columns named like flags: 60000 as "no limit"
            'bdat/common/DRP_ItemTable.json': patch({'$id': 1, 'S_FLG_MIN': 1001, 'S_FLG_MAX': 60000}),
            'bdat/common/22C7CCA1.json': patch({'$id': 1, 'flag': 60000}),
            # a price and a squad reward above 0xC000 are no flags: only the known flag columns are looked at
            'bdat/common/SHP_Prices.json': patch({'$id': 1, 'Price': 50000, 'reward': 0xC100}),
            'gimmick/1501/arrangement_enemypopdata/e.json': {'groups': [{'enemies': [[9, 100]]}]},
            'zone/zone0001/cells.json': {'runs': [[1, 2, 3, 19], [1, 2, 3, 100]]},
        })

    def test_rows_added_by_number(self):
        self.refused({'bdat/common/FLD_NameCondition.json': patch({'$id': 22, 'a': 1})},
                     'adds row 22 by number; give the row a "$name"')
        # a whole JSON table with a row past the game's, and a whole copy of the file
        t = game()[1]
        t.rows.append((0x9999, 5))
        rows = [{'$id': t.base + i, 'ID': '<%08X>' % k, 'a': v} for i, (k, v) in enumerate(t.rows)]
        whole = {'schema': [{'name': 'ID', 'type': 9}, {'name': 'a', 'type': 2}], 'rows': rows}
        self.refused({'bdat/common/FLD_NameCondition.json': whole}, 'adds row 22 by number; add rows with "patch": true')
        g = game()
        g[1] = t
        self.refused({'bdat/common.bdat': write_file(g)}, 'romfs/bdat/common.bdat: adds row 22 of table 7A058ADA')
        # the same table with the game's rows edited, and one without its last rows
        rows[3]['a'] = 77
        self.loads({'bdat/common/FLD_NameCondition.json': dict(whole, rows=rows[:21])})
        self.loads({'bdat/common/FLD_NameCondition.json': dict(whole, rows=rows[:15])})

    def test_a_whole_copy_that_edits_the_games_rows_loads(self):
        g = game()
        g[4].rows[0] = (g[4].rows[0][0], 50000, 0xC200)
        g[1].rows.pop()
        self.loads({'bdat/common.bdat': write_file(g)})
        # a number in an edited row past the first: a flag column, then a region's
        g[0].rows[7] = g[0].rows[7][:3] + (0xC005,) + g[0].rows[7][4:]
        self.refused({'bdat/common.bdat': write_file(g)}, 'row 8, <BC943D14>: flag 49157 by number')
        g[0].rows[7] = g[0].rows[7][:3] + (6151,) + g[0].rows[7][4:]
        g[3].rows[0] = (g[3].rows[0][0], 24)
        self.refused({'bdat/common.bdat': write_file(g)}, 'row 1, <8C44DF98>: region 24 by number', '(table FC830E48)')
        g = game() + [Table(mm3(b'SEG_TerminalZone24'), [(0x11, 9)], [(1,)])]
        self.refused({'bdat/common.bdat': write_file(g)}, 'in a whole copy; ship the table as JSON')

    def test_tables_of_the_mods_own(self):
        row = {'ID': 'h1', 'flg_open': 0, '<5BF33ED8>': 1, '<70BAC821>': 7}
        self.refused({'bdat/common/hex.json': dict(REGION, table='SEG_TerminalZone24', rows=[row])},
                     'write "table": "SEG_TerminalZone@region:<name>"')
        self.refused({'bdat/common/hex.json': dict(REGION, rows=[dict(row, **{'$id': 1})])},
                     'its rows are numbered ("$id"); leave "$id" out')
        self.refused({'bdat/common/mine.json': dict(REGION, table='MyOwnTable', rows=[dict(row, **{'$id': 1})])},
                     'its rows are numbered')
        # the number of a row only a mod can have added, in a column of the hexagon tables of every region
        self.refused({'bdat/common/hex.json': dict(REGION, rows=[dict(row, flg_open=0xC005)])}, 'flag 49157 by number')
        self.loads({'bdat/common/hex.json': dict(REGION, rows=[row, dict(row, **{'$name': 'hex/2', 'ID': 'h2'})])})
        # a region of the game's the mod takes over: its table's name is the game's number
        self.loads({'bdat/common/hex.json': dict(REGION, table='SEG_TerminalZone20', rows=[row])})

    def test_region_sets_by_number_are_still_taken(self):
        for table in ('FLD_RegionSet@region:isle', 'FLD_RegionSet24'):
            self.loads({'bdat/common/set.json': {
                'table': table, 'schema': [{'name': 'ID', 'type': 9}, {'name': 'Set', 'type': 2}],
                'rows': [{'$id': 1, 'ID': 's', 'Set': 20240}]},
                'gimmick/20240/arrangement_itempopdata/points.json': {'records': [{'label': 'a', 'zone': 1501}]}})

    # ---- the other files

    def test_the_region_map(self):
        self.refused({'zone/zone0001.atr': raster((5, 24))}, 'romfs/zone/zone0001.atr: holds region 24 by number')
        mine, theirs = raster(*((i, 31) for i in range(40, 60))), raster()
        self.refused({'zone/zone0001.atr.xpatch': file_patch.make(theirs, mine)}, 'holds region 31 by number')
        self.refused({'zone/zone0001/isle.json': {'runs': [[1, 2, 3, 2], [1, 2, 3, 24]]}},
                     'run 2: region 24 by number; write "@region:<name>"')
        # cells moved between the game's own regions
        moved = raster(*((i, 4) for i in range(40, 60)))
        self.loads({'zone/zone0001.atr': moved})
        self.loads({'zone/zone0001.atr.xpatch': file_patch.make(theirs, moved)})

    def test_the_zone_table(self):
        self.refused({'gimmick/world_info.bin': zones(last=24)}, 'a row for region 24')
        self.refused({'gimmick/world_info.bin': zones(rows=32)}, 'adds rows')
        self.refused({'gimmick/world_info.bin.xpatch': file_patch.make(zones(), zones(rows=32))}, 'adds rows')
        # the same rows, a game row's region changed to a mod's: whole and patched
        self.refused({'gimmick/world_info.bin.xpatch': file_patch.make(zones(), zones(last=24))}, 'a row for region 24')
        self.loads({'gimmick/world_info.bin.xpatch': file_patch.make(zones(), zones(last=90))})
        edited = bytearray(zones())
        edited[100:120] = b'gimmick/1501/other.x'
        self.loads({'gimmick/world_info.bin': bytes(edited)})
        self.loads({'gimmick/world_info.bin.xpatch': file_patch.make(zones(), bytes(edited))})

    def test_whole_placement_files(self):
        for folder in ('20000', '20240', '59999'):
            self.refused({'gimmick/%s/arrangement_itempopdata.gimk' % folder: b'SPT '},
                         'a whole file in a region set; write its records as JSON in arrangement_itempopdata/')
        for folder in ('1501', '10000', '19999', '60000'):   # the game's zones
            self.loads({'gimmick/%s/arrangement_itempopdata.gimk' % folder: b'SPT '})

    def test_an_added_enemy_by_number(self):
        self.refused({'gimmick/1501/arrangement_enemypopdata/e.json': {'groups': [
            {'enemies': [[3, 50]]}, {'enemies': [[4, 50], [10, 50]]}]}},
            'group 2: added enemy row 10 by number; write "@row:<name>"')

    def test_files_of_other_kinds_and_broken_ones_are_let_through(self):
        self.assertEqual(self.loads({'map/ma9990.pieces/pieces.txt': 'xcx-map-pieces 1\n', 'chr/np/x.wimdo': b'24',
                                     'script/a.sb': b'x', 'bdat/common/Broken.json': '{"rows": [',
                                     'bdat/other.bdat': b'not a table file'}), 0)

    # ---- what the line says

    def test_the_first_file_by_name_and_how_many_more(self):
        bad = patch({'ID': 'x', 'zoneID': 24})
        _, why, _, _ = self.look({'zone/zone0001.atr': raster((1, 30)), 'bdat/common/FLD_WeatherRefer.json': bad,
                                  'bdat/common/FLD_ZoneEnvSe.json': bad})
        self.assertTrue(why.startswith('romfs/bdat/common/FLD_WeatherRefer.json: '), why)
        self.assertTrue(why.endswith('(and 2 more files)'), why)

    def test_before_the_games_files_are_mounted(self):
        # what needs the game's tables waits; what doesn't is refused at once
        bad, _, later, _ = self.look({'bdat/common/FLD_NameCondition.json': patch({'$id': 22, 'a': 1})}, mounted=False)
        self.assertEqual((bad, later), (False, True))
        bad, _, later, _ = self.look({'bdat/common/FLD_WeatherRefer.json': patch({'ID': 'x', 'zoneID': 24})}, mounted=False)
        self.assertEqual((bad, later), (True, False))

    def test_text_in_many_languages(self):
        files = {'bdat/%s/common_ms/F05B0D47.json' % f: patch({'$id': 3, 'name': 'x'})
                 for f in ('us', 'jp', 'fr', 'ge', 'it', 'sp')}
        files['bdat/common/FLD_FieldNameList.json'] = patch({'$id': 1, 'name': 5})
        for f in ('jp', 'fr', 'ge', 'it', 'sp'):
            (self.game / 'bdat' / f).mkdir(exist_ok=True)
            (self.game / 'bdat' / f / 'common_ms.bdat').write_bytes(write_file(text()))
        # seven of the game's files, four of them kept at a time: the English one, which two of the mod's files need, may
        # be read again, as the folders' order (the file system's) has it
        self.assertIn(self.loads(files), (7, 8))


if __name__ == '__main__':
    unittest.main()
