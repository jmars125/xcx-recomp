"""How hard a FrontierNav site is to get to (tools/savegen/difficulty.py), and the order further probes follow, on
made-up tables and placement files: no game data, every row here is invented."""
import contextlib
import io
import json
import re
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
import savegen_fixture as F  # noqa: E402
import savegen_enemies_test as ET  # noqa: E402
import savegen_visited_test as VT  # noqa: E402
import savegen_world_test as WT  # noqa: E402
import difficulty as D  # noqa: E402
import missions as M  # noqa: E402
import places as P  # noqa: E402
import savegen  # noqa: E402
import world as W  # noqa: E402

FLAT = (0, 0, 0)
RATINGS = {101: 3, 103: 4, 201: 2}          # the others 1
# where the sites are, 1000 m apart; 105 is in no placement file
SPOTS = {1501: {101: (0, 0, 0), 102: (1000, 0, 0), 103: (2000, 0, 0), 104: (3000, 0, 0)}, 1601: {201: (0, 0, 0)}}
# CHR_EnList rows from 0: these levels at most. Rows 6 and 11 are tyrants of the survey map
LEVELS = (1, 1, 1, 5, 80, 90, 7, 10, 20, 30, 60, 99)
TYRANT = 11                                 # its hex is beside 103 and the easier 104
POINTS = {1501: [((10, 0, 0), 7), ((0, 20, 0), 8), ((0, 0, 30), 9), ((0, 0, 149), 9),  # 101: 10, 20, 30, 30
                 ((0, 151, 0), 7), ((200, 0, 0), 7), ((300, 0, 0), 7),                  # too far from it
                 ((1000, 0, 5), 9), ((1000, 0, 6), 6), ((1001, 0, 6), 6), ((1002, 0, 6), 6),   # 102: 30, and a tyrant
                 ((2000, 0, 0), 7), ((2000, 90, 90), 8)],                              # 103: 10, 20
          1601: [((9999, 0, 0), 7)]}                                                   # nobody near 201


def spec():
    sp = WT.map_spec()
    sp['CHR_EnList'] = (['LvMax'], {i: {'LvMax': v} for i, v in enumerate(LEVELS, 1)})
    sp['FnetVeinList'] = (['name', D.RATING], {
        r: {'name': WT.PLACE + r, D.RATING: RATINGS.get(s, 1)} for s, r in W.SITE_ROWS.items()})
    columns, rows = sp[P.LOCATIONS]
    sp[P.LOCATIONS] = [*columns, M.TEXT_COL], {
        i: {**r, M.TEXT_COL: 'Place%d' % i} for i, r in rows.items()}
    columns, rows = sp[W.HEX_TABLES[2]]
    far = {len(rows) + n: {W.COLUMN: 2 * s, W.ROW: 50, 'flg_open': WT.OPEN + s, 'seg_type': W.SITE,
                     'fieldLoc_id': WT.PLACE + W.SITE_ROWS[s]} for n, s in enumerate((103, 104, 105), 1)}
    far[len(rows) + 4] = {W.COLUMN: 207, W.ROW: 50, 'flg_open': WT.OPEN + 30, 'seg_type': W.SEGMENT, 'seg_id': 30}
    sp[W.HEX_TABLES[2]] = columns, {**rows, **far}
    sp['SEG_NormalList'][1][30] = {'flg_evt_stat': WT.STAT + 30, 'evt_clear_type': W.TYRANT_CLEARS,
                                   'evt_clear_value1': TYRANT, 'zone': 2}
    return sp


def files(spots=None, points=None):
    out = {}
    for m, at in (SPOTS if spots is None else spots).items():
        out['gimmick/%d/arrangement_locationdata.gimk' % m] = VT.placement(
            [('PLACE%d' % (WT.PLACE + W.SITE_ROWS[s]), spot, FLAT, (9, 9, 9)) for s, spot in at.items()])
    for m, at in (POINTS if points is None else points).items():
        rows = sorted({row for _, row in at})
        out['gimmick/%d/arrangement_enemypopdata.gimk' % m] = ET.placement(
            [(spot, rows.index(row)) for spot, row in at], [[(row, 100)] for row in rows])
    return out


def world(placed=None, archive=True, sp=None):
    """A World after chapter 2, as savegen.py makes it; placed: its placement files."""
    placed = files() if placed is None else placed
    game = savegen.Game(F.tables(sp or spec()))
    if archive:
        game.t.archive = SimpleNamespace(has=placed.__contains__, read=placed.__getitem__)
    st = savegen.State(game)
    st.party_level, st.story = 1, 2007
    return W.World(st, game.t, D)


class DifficultyTest(unittest.TestCase):
    def around(self):
        w = world()
        return D.levels_around(w, 'location', w.site_zone, {
            s: 'PLACE%d' % p for s, p in w.site_place.items() if s in w.site_zone})

    def test_the_enemies_around_a_site(self):
        around = self.around()
        self.assertEqual(around[101], 30)       # of 10, 20, 30 and 30 the upper of the two in the middle
        self.assertEqual(around[102], 30)       # the tyrant three times beside it doesn't count
        self.assertEqual(around[103], 20)

    def test_nobody_around_is_as_usual_on_that_continent(self):
        around = self.around()
        self.assertEqual((around[104], around[105]), (30, 30))      # no enemy near; in no placement file
        self.assertEqual(around[201], 0)                            # and where no site has any

    def test_a_step_of_the_rating_is_ten_levels(self):
        sites = D.sites(world())
        self.assertEqual({s: sites[s] for s in (101, 102, 103, 104, 105, 201)},
                         {101: 50, 102: 30, 103: 50, 104: 30, 105: 30, 201: 10})
        self.assertEqual(set(sites), set(W.SITE_ROWS))

    def test_the_rating_alone_without_the_placement_files(self):
        for w in (world(archive=False), world({})):
            self.assertEqual([D.sites(w)[s] for s in (101, 102, 103, 201)], [20, 0, 30, 10])

    def test_a_treasure_box_has_its_own_rating_and_place(self):
        placed = {**files(), 'gimmick/1501/arrangement_tboxpopdata.gimk': VT.placement(
            [('CHEST', (2000, 0, 0), FLAT, FLAT), ('TIN', (5000, 0, 0), FLAT, FLAT)])}
        sp = spec()
        columns, rows = sp[W.BOXES]
        names = {WT.BOX: 'Chest', WT.EASY_BOX: 'Tin'}
        sp[W.BOXES] = [*columns, M.TEXT_COL], {i: {**r, M.TEXT_COL: names.get(i, '')} for i, r in rows.items()}
        boxes = D.boxes(world(placed, sp=sp))
        self.assertEqual((boxes[WT.BOX], boxes[WT.EASY_BOX]), (20 + 30, 20 + 10))   # nobody near Tin: as at Chest
        self.assertEqual(boxes[WT.CITY_BOX], 0)                                     # New LA's: the rating alone

    def test_a_damaged_file_is_named(self):
        for kind in ('location', 'enemypop'):
            path = 'gimmick/1601/arrangement_%sdata.gimk' % kind
            err = io.StringIO()
            with self.subTest(kind), self.assertRaises(SystemExit), contextlib.redirect_stderr(err):
                D.sites(world({**files(), path: files()[path][:40]}))
            self.assertIn(path, err.getvalue())


class OrderTest(unittest.TestCase):
    """Further probes: 102, 104 and 105 are alike and the easiest, then 101 and 103."""
    ORDER = [102, 104, 105, 101, 103]

    def made(self, *args):
        with tempfile.TemporaryDirectory() as d:
            game = F.fake_game(Path(d) / 'game', spec(), files())
            with contextlib.redirect_stderr(io.StringIO()):
                savegen.main(['--game', game, 'state', '--after', '2', '--learned', 'off', *args,
                              '--out', d + '/o.txt', '--report', d + '/r.json'])
            return json.loads(Path(d, 'r.json').read_text())['map']['2']

    def placed(self, *args):
        """The sites in the order the zone gives them a probe."""
        order, real = [], W.Zone.add
        with mock.patch.object(W.Zone, 'add', lambda zone, site: (order.append(site), real(zone, site))):
            self.made(*args)
        return order

    def test_the_survey_goes_to_the_easiest_first(self):
        self.assertEqual(self.placed('--survey', 'primordia=100'), self.ORDER)
        self.assertEqual(self.placed('--survey', 'primordia=5'), self.ORDER[:1])

    def test_what_the_story_asks_for_goes_to_the_easiest_first(self):
        zone = world().raised(2)
        while zone.step():
            pass
        self.assertEqual(zone.added, self.ORDER)
        with mock.patch.object(savegen.world, 'finished_asks', lambda *_: [('a mission', W.SHARE, 4)]), \
                mock.patch.dict(WT.SHARES, {4: (2, 1000)}):
            self.assertEqual(self.placed('--level', '1'), self.ORDER[:2])      # 102 alone is 5 points of 60

    def test_sites_asked_for_keep_their_numbers(self):
        self.assertEqual(list(self.made('--fn-sites', 'primordia=2')['probes']), ['101', '102'])
        self.assertEqual(self.placed('--survey', 'primordia=100', '--fn-sites', '104,102=0'), [105, 101, 103])

    def test_a_tyrant_gets_its_probe_by_number(self):
        self.assertEqual(self.placed('--tyrants', str(TYRANT)), [103])

    def test_it_is_worked_out_once_and_only_when_a_probe_needs_it(self):
        with mock.patch.object(D, 'sites', side_effect=D.sites) as sites:
            self.made('--survey', 'primordia=100')
            self.assertEqual(sites.call_count, 1)
        with mock.patch.object(D, 'sites', side_effect=AssertionError):
            self.made('--fn-sites', 'primordia', '--tyrants', 'primordia')
            self.made('--fn-sites', '101', '--survey', 'primordia=5')       # the one asked for is enough
            with self.assertRaises(AssertionError):
                self.made('--survey', 'primordia=5')


class TypicalTest(unittest.TestCase):
    """Primordia has 102, 104 and 105 at 30 and 101 and 103 at 50; tyrants at 5, 80, 90 and 99; boxes at 10 and 30."""

    def filled(self, stage, level, **empty):
        w = world()
        w.st.party_level = level
        w.st.flags[(1, W.FLIGHT_FLAG)] = empty.get('flies', 0)
        zone = w.zone(2)
        zone.empty |= set(empty.get('empty', ()))
        zone.fill(stage)
        return sorted(zone.probes), zone.cleared

    def test_the_easiest_part_of_what_is_in_reach(self):
        self.assertEqual(self.filled(W.FOOT, 19), ([], set()))          # ten levels above the party's is the limit
        self.assertEqual(self.filled(W.FOOT, 20), ([102, 104], set()))          # half of three
        self.assertEqual(self.filled(W.SKELL, 40), ([101, 102, 104, 105], {9}))         # of five, and the easier box
        self.assertEqual(self.filled(W.FLIGHT, 99), ([101, 102, 103, 104, 105], {2, 3, 9}))
        self.assertEqual(self.filled(W.FLIGHT, 89)[1], {3, 9})          # a tyrant above the party's level: one of two

    def test_what_no_probe_shows_stays_as_it_is(self):
        self.assertEqual(self.filled(W.FLIGHT, 99, empty=[101]), ([102, 103, 104, 105], {9}))

    def test_two_sites_wait_for_flight(self):
        with mock.patch.object(W, 'BY_FLIGHT', {102}):
            self.assertEqual(self.filled(W.SKELL, 20)[0], [104, 105])
            self.assertEqual(self.filled(W.FLIGHT, 20)[0], [104, 105])      # chapter 9 over, the flight mission not
            self.assertEqual(self.filled(W.FLIGHT, 20, flies=1)[0], [102, 104, 105])

    def map(self, past=(), flags=(), level=99, asks=None, **opts):
        """(the world's state, its zones' report) with these chapters over."""
        w = world()
        st, rows = w.st, {savegen.CHAPTER_ROWS.get(n) for n in past}
        st.party_level = level
        st.flags.update({(1, f): 1 for f in flags})
        with mock.patch.object(W, 'finished', lambda _, row: row in rows or row in past), \
                mock.patch.object(W.Zone, 'fill', autospec=True, side_effect=W.Zone.fill) as fill:
            report = W.apply(st, {'map': 'typical', **opts}, w.t, asks, D)
        return st, report, {c.args[0].number: c.args[1] for c in fill.call_args_list}

    def test_a_continent_opens_with_its_chapter_or_with_a_skell(self):
        self.assertEqual(self.map()[2], {})
        self.assertEqual(self.map([2])[2], {2: W.FOOT})
        self.assertEqual(self.map([2, 3, 4])[2], {2: W.FOOT, 4: W.FOOT})
        self.assertEqual(self.map([2, 3, 4, 5])[2], dict.fromkeys((2, 4, 5), W.FOOT))
        every = (2, 4, 5, 6, 7)
        self.assertEqual(self.map([2, 3, 4, 5, 6])[2], dict.fromkeys(every, W.SKELL))
        self.assertEqual(self.map([2, W.LICENSE_MISSION])[2], dict.fromkeys(every, W.SKELL))
        self.assertEqual(self.map([2, 6, 9])[2], dict.fromkeys(every, W.FLIGHT))
        self.assertEqual(self.map([2], [W.FLIGHT_FLAG])[2], dict.fromkeys(every, W.FLIGHT))

    def test_the_guide_has_the_same_numbers(self):
        text = ' '.join((ROOT / 'docs' / 'save-generator.md').read_text(encoding='utf-8').split())
        rows = re.findall(r'\| (on foot|with a Skell)[^|]*\| (\S+) \| (\S+) \| (\S+) \|', text)
        self.assertEqual([[1 if x == 'all' else int(x.strip('%')) / 100 for x in shares] for _, *shares in rows],
                         [[W.SHARES[s][k] for k in (W.SITE, W.BOX_CLEARS, W.TYRANT_CLEARS)]
                          for s in (W.FOOT, W.SKELL, W.FLIGHT)])
        chapters = re.search(r'\(Primordia (\d+), Noctilum (\d+), Oblivia (\d+)\)', text)
        self.assertEqual(dict(zip((2, 4, 5), map(int, chapters.groups()))), W.LED_TO)
        self.assertEqual({int(s) for s in re.search(r'Sites (\d+) and (\d+) wait until', text).groups()},
                         W.BY_FLIGHT)

    def test_boxes_go_by_the_enemies_around_them_too(self):
        hard = {WT.BOX: 10, WT.EASY_BOX: 20}
        with mock.patch.object(W.World, 'box_difficulty', lambda _, box: hard[box]):
            self.assertEqual(self.filled(W.SKELL, 40)[1], {1})         # the one with the higher rating

    def test_the_notes(self):
        note = lambda *a, **k: [n for n in self.map(*a, **k)[0].notes if 'typical' in n]
        self.assertEqual(note([2], level=9), ['map: typical of a player at level 9, on foot'])
        self.assertEqual(note([2, 6], level=27), ['map: typical of a player at level 27, with a Skell'])
        self.assertEqual(note([2], fn_sites='only'), [
            'map: nothing is left for typical: the other options name every continent'])
        # a share out of reach there is not put down to the map options
        notes = self.map([2], level=20, asks=[('the story', W.SHARE, 4)])[0].notes
        self.assertTrue([n for n in notes if 'asks for' in n and n.endswith('(out of reach without treasure boxes; '
                                                                           '--survey opens those too)')], notes)

    def test_every_continent_is_written_whole(self):
        _, report, _ = self.map([2])
        self.assertLessEqual({2, 4, 5, 6, 7}, set(report))
        self.assertFalse([z for z in (2, 4, 5, 6, 7) if 'raised_only' in report[z]])

    def test_the_other_options_win(self):
        st, report, filled = self.map([2, 6], fn_sites='103')
        self.assertEqual((list(report[2]['probes']), 2 in filled, st.typical), (['103'], False, [4, 5, 7, 6]))

    def test_what_the_story_asks_for_is_added(self):
        """With 15% asked for, the easiest sites left follow; on a zone the options name it does not."""
        ask = [('the story', W.SHARE, 1)]
        _, without, _ = self.map([2], level=20)
        st, report, _ = self.map([2], level=20, asks=ask)
        self.assertLess(without[2]['rate'], 15)
        self.assertGreaterEqual(report[2]['rate'], 15)
        self.assertEqual((without[2]['probes_added'], report[2]['probes_added']), ([], [101, 105]))
        self.assertEqual(self.map([2], level=20, asks=ask, fn_sites='102')[1][2]['probes_added'], [])

    def test_a_site_the_story_names_gets_its_probe(self):
        """On a typical map it does, in reach or not; on a zone the options name it does not."""
        with mock.patch.multiple(W, SEEN_SITE=103, SEEN_FROM=2007):
            report = self.map(level=1, asks=[('the story', W.PROBE, 2)])[1]
            self.assertEqual((list(report[2]['probes']), list(report[4]['probes'])), (['103'], ['201']))
            report = self.map(level=1, asks=[('the story', W.PROBE, 2)], fn_sites='102,201=0')[1]
            self.assertEqual((list(report[2]['probes']), list(report[4]['probes'])), (['102'], []))

    def test_the_table_file_alone_is_not_enough(self):
        for archive, rules in ((False, D), (True, None)):
            w, err = world(archive=archive), io.StringIO()
            with self.subTest(archive=archive), self.assertRaises(SystemExit), contextlib.redirect_stderr(err):
                W.apply(w.st, {'map': 'typical'}, w.t, None, rules)
            self.assertIn('needs the whole game', err.getvalue())

    def test_another_word_is_refused(self):
        with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()):
            self.map(map='tipical')


if __name__ == '__main__':
    unittest.main()
