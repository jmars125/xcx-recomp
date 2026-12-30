"""`savegen.py enemies` (tools/savegen/enemies.py) on a made-up enemy table, names and placement files."""
import contextlib
import io
import struct
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / 'tools' / 'savegen'))
import didyoumean  # noqa: E402
import enemies as E  # noqa: E402
import missions  # noqa: E402
import savegen  # noqa: E402

NAMES = {1: 'Brass Kettle', 2: ' Kettle ', 3: '[ST:x]Old Tom, the Kettle[/ST]', 4: 'Copper Pan', 5: '', 6: 'Copper Pen'}


def placement(points, groups, count=None):
    """A placement file: points are (position, group), groups are lists of (enemy row, chance)."""
    out = struct.pack('<4sII4x', b'SPT ', 1, 2)
    out += struct.pack('<4sHHI4x', b'GIMK', 1, len(points) if count is None else count, 16 + 56 * len(points))
    for at, group in points:
        out += struct.pack('<8x3f32xI', *at, group)
    out += struct.pack('<4sHHI4x', b'GMEP', 5, len(groups), 16 + 152 * len(groups))
    for slots in groups:
        words = [w for slot in slots for w in slot]
        out += struct.pack('<38I', *words, *[0] * (38 - len(words)))
    return out


def files():
    return {
        1501: placement([((10, 20, 30), 0), ((11, 21, 31), 1), ((10, 20, 30), 0)],
                        [[(1, 100)], [(1, 30), (4, 70), (5, 0)]]),
        1502: placement([((1, 2, 3), 0), ((4, 5, 6), 0), ((7, 8, 9), 0), ((7, 8, 10), 0)], [[(2, 100), (0, 100)]]),
        2201: placement([((-1.25, 0, 5), 0)], [[(3, 100), (3, 50)]]),
    }


class Archive:
    def __init__(self, placed, names=None, folder='us'):
        self.placed, self.names, self.folder = placed, NAMES if names is None else names, folder

    def has(self, path):
        return int(path.split('/')[1]) in self.placed

    def read(self, path):
        assert path == 'gimmick/%s/arrangement_enemypopdata.gimk' % path.split('/')[1]
        return self.placed[int(path.split('/')[1])]

    def tables(self, path):
        if path != 'bdat/%s/common_ms.bdat' % self.folder:
            raise KeyError(path)
        return {E.NAMES: ((), [{'_id': i, missions.TEXT_COL: n} for i, n in self.names.items()])}


class Tables:
    def __init__(self, archive):
        self.archive = archive

    def rows(self, table, columns=()):
        if table == 'SEG_NormalList':
            return [dict(zip(columns, r)) for r in ((4, 3), (3, 6), (2, 5))]        # only the tyrant 3 has a segment
        assert table == 'CHR_EnList'
        return [dict(zip(['Name', 'LvMin', 'LvMax', 'PopParamID', E.TYRANT], r)) for r in (
            (0, 0, 0, 0, 0),
            (1, 11, 20, 1, 0),      # 1 Brass Kettle, on two spots
            (2, 97, 97, 2, 0),      # 2 Kettle, squad missions only
            (3, 40, 41, 3, 1),      # 3 the tyrant
            (4, 5, 5, 9, 0),        # 4 Copper Pan, no such PopParam row
            (5, 1, 1, 1, 1),        # 5 no name, never comes
            (6, 7, 7, 1, 1))]       # 6 Copper Pen, a tyrant placed nowhere

    def by_id(self, table):
        assert table == 'CHR_EnPopParam'
        a, b = E.HOURS
        return {1: {a: 0, b: 0, E.WEATHER: E.ANY_WEATHER}, 2: {a: 19, b: 5, E.WEATHER: E.ANY_WEATHER},
                3: {a: 0, b: 7, E.WEATHER: 0x10}}


def load(placed=None, lang='en', **kw):
    return E.Enemies(Tables(Archive(files() if placed is None else placed, **kw)), HERE, lang)


class Case(unittest.TestCase):
    def refused(self, text, f, *a, **kw):
        err = io.StringIO()
        with contextlib.redirect_stderr(err), self.assertRaises(didyoumean.UsageError) as e:
            f(*a, **kw)
        self.assertIn(text, str(e.exception))


class Placement(Case):
    def test_positions_and_groups(self):
        p = E.placed(files()[1501])
        self.assertEqual(p, {1: {(10, 20, 30): False, (11, 21, 31): True}, 4: {(11, 21, 31): True}})

    def test_the_same_enemy_twice_in_a_group_stands_alone_and_row_0_is_nobody(self):
        self.assertEqual(E.placed(files()[2201]), {3: {(-1.25, 0, 5): False}})
        squad = E.placed(files()[1502])
        self.assertEqual((list(squad), set(squad[2].values())), ([2], {False}))

    def test_damaged_files_are_named(self):
        good = files()[1501]
        for bad in (good[:40], b'XXX' + good[3:], good[:16] + b'GIMX' + good[20:], good.replace(b'GMEP', b'GMEX'),
                    placement([((1, 2, 3), 4)], [[(1, 100)]]), placement([((1, 2, 3), 0)], [[(1, 100)]], count=2)):
            self.refused('gimmick/1501/arrangement_enemypopdata.gimk in the game files is damaged', load, {1501: bad})


class Find(Case):
    def test_a_number_is_a_row(self):
        self.assertEqual(load().find('4'), [4])
        self.assertEqual(load().find('6'), [6])
        self.refused('enemy row 7: 0 to 6', load().find, '7')

    def test_every_name_with_the_word_the_ordinary_maps_first(self):
        # Kettle fits best, but only squad missions have it
        self.assertEqual(load().find('kettle'), [1, 3, 2])
        self.assertEqual(load(names={**NAMES, 1: 'Kettle'}).find('kettle'), [1, 3, 2])        # two of one name
        both = {**files(), 1502: placement([((1, 2, 3), 0)], [[(2, 100), (1, 100)]])}
        self.assertEqual([load(both).met(i) for i in (1, 2, 6)], [0, 1, 2])         # on both kinds of map: ordinary

    def test_the_best_fit_first_among_equals(self):
        both = {1501: placement([((1, 1, 1), 0)], [[(1, 1), (2, 1), (3, 1)]])}
        self.assertEqual(load(both).find('kettle'), [2, 1, 3])

    def test_tyrants_only(self):
        self.assertEqual(load().find('kettle', tyrants=True), [3])
        self.assertEqual(load().find('copper pan', tyrants=True), [6])

    def test_a_close_name_does_and_a_placed_one_leads(self):
        self.assertEqual(load().find('coper pon'), [4, 6])
        self.assertEqual(load().find('coper pann'), [4])
        self.assertEqual(load().find('copper pam'), [4, 6])       # 6 fits a little less, and comes too
        self.assertEqual(load().find('copper pein'), [4, 6])      # 6 fits better, but is placed nowhere

    def test_nothing_close(self):
        self.refused("no enemy named 'zzz'", load().find, 'zzz')
        self.refused("no tyrant named 'zzz'", load().find, 'zzz', tyrants=True)
        self.refused("no enemy named 'brazen'", load().find, 'brazen')         # a little like some
        self.refused("no enemy named 'the'", load().find, 'the')

    def test_names_come_from_the_language_folder(self):
        self.assertEqual(load(folder='ge', lang='de').name(1), 'Brass Kettle')
        self.refused("no enemy names in language folder 'fr'", load, lang='fr')


class Text(Case):
    def test_about(self):
        en = load()
        self.assertEqual(en.about(1), '1     Brass Kettle, level 11-20, all day')
        self.assertEqual(en.about(2), '2     Kettle, level 97, 19:00 to 05:00')
        self.assertEqual(en.about(3), '3     Old Tom, the Kettle (tyrant, on the survey map), level 40-41, '
                                      '00:00 to 07:00, only in some weather')
        self.assertEqual(en.about(4), '4     Copper Pan, level 5, all day')
        self.assertEqual(en.about(5), '5     (no name) (tyrant), level 1, all day')
        self.assertTrue(en.about(6).startswith('6     Copper Pen (tyrant), level'))

    def test_places(self):
        en = load()
        self.assertEqual(en.places(1), ['      10.0,20.0,30.0  Primordia', '      11.0,21.0,31.0  Primordia (or another '
                                                                           'enemy)'])
        self.assertEqual(en.places(3), ['      -1.2,0.0,5.0  Sylvalum'])
        self.assertEqual(load({6000: files()[2201]}).places(3), ['      6000:-1.2,0.0,5.0  map 6000'])
        self.assertEqual(en.places(2)[0], '      1.0,2.0,3.0  Primordia in squad missions, not by warp')
        self.assertEqual(load({8000: files()[1501]}).places(4), ['      11.0,21.0,31.0  map 8000, not by warp (or another '
                                                                 'enemy)'])

    def test_the_listing_shortens_only_a_list_of_several(self):
        en = load()
        self.assertEqual(E.listing(en, '2').splitlines()[1:], en.places(2))
        text = E.listing(en, 'kettle').splitlines()
        self.assertEqual([x.split()[0] for x in text if not x.startswith(' ')], ['1', '3', '2'])
        self.assertEqual(text[-1], '      and 1 more: savegen.py enemies 2')
        self.assertEqual(text[-4:-1], en.places(2)[:3])
        self.assertNotIn('more', '\n'.join(text[:-1]))

    def test_an_enemy_without_a_spawn_point(self):
        self.assertIn('no spawn point in the placement files', E.listing(load(), '6'))
        self.assertNotIn('no spawn point', E.listing(load(), '1'))

    def test_a_long_list_is_cut(self):
        text = E.listing(load(), 'kettle', shown=1)
        self.assertEqual(text.splitlines()[-1], '2 more kinds; use more of the name, --tyrants or --all')
        self.assertEqual(E.listing(load(), 'kettle', every=True, shown=1), E.listing(load(), 'kettle'))
        self.assertEqual(text.splitlines()[0], load().about(1))
        self.assertEqual(len(text.splitlines()), 4)
        self.assertNotIn('more kinds', E.listing(load(), 'kettle', shown=3))
        self.assertIn('Old Tom', E.listing(load(), 'kettle', tyrants=True))


class Command(Case):
    def run_main(self, *args):
        old = savegen.Game, savegen.Tables
        savegen.Tables = lambda game, bdat: Tables(Archive(files()))
        savegen.Game = lambda t: SimpleNamespace(t=t)
        out = io.StringIO()
        try:
            with contextlib.redirect_stdout(out):
                savegen.main(list(args))
        finally:
            savegen.Game, savegen.Tables = old
        return out.getvalue()

    def test_the_command_prints_the_listing(self):
        self.assertEqual(self.run_main('--game', str(HERE), 'enemies', 'old', 'kettle', '--lang', 'en'),
                         E.listing(load(), 'old kettle') + '\n')
        self.assertTrue(self.run_main('--game', str(HERE), 'enemies', '--tyrants', 'copper', 'pan').startswith('6 '))
        self.assertTrue(self.run_main('--game', str(HERE), 'enemies', 'kettle', '--all'))

    def test_it_needs_the_game_folder(self):
        self.refused('enemies needs --game', self.run_main, '--bdat', 'x', 'enemies', 'kettle')


if __name__ == '__main__':
    unittest.main()
