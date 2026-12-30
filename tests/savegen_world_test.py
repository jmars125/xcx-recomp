"""The map of a made save (tools/savegen/world.py) on made-up tables: no game data, every row here is invented.

The invented map. Primordia (zone 2) has two FrontierNav sites, 101 and 102, far enough apart to share no hex:
    101 at column 2, row 2: beside it a treasure box, two tyrants, a mission's segment, a step's segment, an event's
    102 at column 5, row 5: beside it a box of difficulty 5, a box with a further condition, an easy box, a tyrant
and one hex of the type no save shows. Noctilum (zone 4) has site 201 with one tyrant. Zone 16, a district of New LA,
has a mission's segment and a box, and no site."""
import contextlib
import io
import json
import sys
import tempfile
import unittest
from unittest import mock
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import savegen_fixture as F  # noqa: E402
import gameconst as K  # noqa: E402
from fnlayouts import LAYOUTS  # noqa: E402
import places as P  # noqa: E402
from rules import OBJECTIVES  # noqa: E402
import savegen  # noqa: E402
import world as W  # noqa: E402

PLACE = 500                     # the place of FnetVeinList row n is PLACE + n
OPEN, STAT = 20000, 9000        # a hex's flag and a segment's flag: + its SEG_NormalList row
MISSION, STEP = 1000, 1002      # a mission, and a step of another
BOX, HARD_BOX, LOCKED_BOX, EASY_BOX, CITY_BOX = 1, 2, 3, 4, 5
WEAK, STRONG, FAR, OTHER = 3, 4, 5, 6           # CHR_EnList rows, from 0
# segment: (column, row), what clears it, which row of that
PRIMORDIA = {1: ((2, 1), 3, BOX), 2: ((2, 3), 4, STRONG), 3: ((1, 1), 4, WEAK), 4: ((1, 2), 2, MISSION),
             5: ((3, 1), 2, STEP), 6: ((3, 2), 5, 0),
             7: ((5, 4), 3, HARD_BOX), 8: ((5, 6), 3, LOCKED_BOX), 9: ((4, 5), 3, EASY_BOX), 10: ((4, 6), 4, FAR)}
SITE_HEX = {101: 11, 102: 12, 201: 13}          # site -> the n of its hex's flag, OPEN + n
UNUSED_HEX, BESIDE_101, BESIDE_102 = 14, {1, 2, 3, 4, 5, 6}, {7, 8, 9, 10}
SHARE_MISSION, OFFERED = 1010, 1020
SHARES = {1: (2, 1500), 2: (4, 1000), 3: (-1, 500), 4: (2, 9000), 5: (16, 5000), 6: (2, 1346), 7: (2, 1347),
          8: (-1, 300), 9: (2, 4600), 10: (-1, 9000)}
PROBED = {1: 102, 2: 201, 3: 0}                 # a FNStat row -> the site that needs a probe; 0: a total
HEX_COLS = [W.COLUMN, W.ROW, 'flg_open', 'seg_type', 'seg_id', 'fieldLoc_id']
KIND_OF = {1: 1, 2: 2, 3: 3, 4: 4}


def hexes(segments, sites=(), unused=(), other=()):
    rows = [{W.COLUMN: c, W.ROW: r, 'flg_open': OPEN + i, 'seg_type': 2, 'seg_id': i} for i, (c, r) in segments]
    rows += [{W.COLUMN: c, W.ROW: r, 'flg_open': OPEN + SITE_HEX[s], 'seg_type': 1,
              'fieldLoc_id': PLACE + W.SITE_ROWS[s]} for s, (c, r) in sites]
    rows += [{W.COLUMN: c, W.ROW: r, 'flg_open': OPEN + i, 'seg_type': 4} for i, (c, r) in unused]
    rows += [{W.COLUMN: c, W.ROW: r, 'flg_open': OPEN + i, 'seg_type': 3} for i, (c, r) in other]
    return HEX_COLS, dict(enumerate(rows, 1))


def map_spec():
    sp = F.spec()
    sp['FLD_questlist'] = ([*sp['FLD_questlist'][0], K.TASK_ID, K.OFFER_COL], sp['FLD_questlist'][1])
    quest = sp['FLD_questlist'][1]
    quest[STEP] = {'prt_quest_id': STEP - 1, K.STEP_INDEX: 100 + STEP}
    quest[STEP - 1]['next_quest_a'] = STEP
    segments = {i: {'flg_evt_stat': STAT + i, 'evt_clear_type': ty, 'evt_clear_value1': v, 'zone': 2}
                for i, (_, ty, v) in PRIMORDIA.items()}
    segments[8][W.CLEAR_CONDITION] = 1
    segments[20] = {'flg_evt_stat': STAT + 20, 'evt_clear_type': 4, 'evt_clear_value1': OTHER, 'zone': 4}
    segments[21] = {'flg_evt_stat': STAT + 21, 'evt_clear_type': 2, 'evt_clear_value1': MISSION, 'zone': 16}
    segments[22] = {'flg_evt_stat': STAT + 22, 'evt_clear_type': 3, 'evt_clear_value1': CITY_BOX, 'zone': 16}
    # mission SHARE_MISSION needs row 1 of each condition list, and its step asks for row 2 of each
    F.cond(sp, 900, (W.SHARE, 1), (W.PROBE, 1))
    F.cond(sp, 901, (W.SHARE, 2), (W.PROBE, 2))
    F.cond(sp, 902, (W.PROBE, 2), (6, 20))
    quest[OFFERED] = {K.OFFER_COL: 902}
    quest[SHARE_MISSION].update({K.OFFER_COL: 902})
    quest[SHARE_MISSION].update({'GameCondition': 900, 'next_quest_a': SHARE_MISSION + 1})
    quest[SHARE_MISSION + 1] = {'prt_quest_id': SHARE_MISSION, K.STEP_INDEX: 150, K.TASK_ID: 1}
    # places: 1 to 4 one of each kind in zone 2, 5 a landmark in zone 4, 6 one in Volitaris, then the sites'
    zones = {1: 2, 2: 2, 3: 2, 4: 2, 5: 4, 6: 21, **{i: 21 for i in P.UNPLACED}}
    zones.update({PLACE + r: 2 if s < 200 else 4 for s, r in W.SITE_ROWS.items()})
    sp.update({
        'SEG_NormalList': (['flg_evt_stat', 'evt_clear_type', 'evt_clear_value1', 'zone', W.CLEAR_CONDITION], segments),
        W.HEX_TABLES[2]: hexes([(i, at) for i, (at, _, _) in PRIMORDIA.items()], [(101, (2, 2)), (102, (5, 5))],
                               [(UNUSED_HEX, (8, 8))]),
        W.HEX_TABLES[4]: hexes([(20, (3, 4))], [(201, (3, 3))]),
        W.HEX_TABLES[16]: hexes([(21, (0, 0)), (22, (0, 1))], other=[(23, (1, 0))]),
        **{W.HEX_TABLES[z]: hexes([], unused=[(90 + z, (0, 0))]) for z in (3, 5, 6, 7, 10, 13, 14, 15)},
        'SEG_ScorePoint': (['type', 'fld_Open', 'fld_Clear', 'nla_Open', 'nla_Clear'], {
            1: {'type': 1, 'fld_Clear': 1}, 2: {'type': 2, 'fld_Open': 1, 'fld_Clear': 4, 'nla_Clear': 1}}),
        'SEG_ExploreReward': (['zone', 'need_rate', 'flag_index'], {
            1: {'zone': 2, 'need_rate': 10, 'flag_index': 9}, 2: {'zone': 2, 'need_rate': 90, 'flag_index': 10},
            3: {'zone': 4, 'need_rate': 5, 'flag_index': 11}, 4: {'zone': 2, 'need_rate': 0, 'flag_index': 0}}),
        W.BOXES: ([W.DIFFICULTY], {BOX: {W.DIFFICULTY: 4}, HARD_BOX: {W.DIFFICULTY: 5}, LOCKED_BOX: {W.DIFFICULTY: 1},
                                   EASY_BOX: {W.DIFFICULTY: 2}, CITY_BOX: {W.DIFFICULTY: 1}}),
        P.LOCATIONS: (['flg', P.KIND, P.MENU_ROW], {
            i: {'flg': 6000 + i, P.KIND: KIND_OF.get(i, 5 if i > PLACE else 1), P.MENU_ROW: 1000 + i} for i in zones}),
        P.LOCATION_MENU: ([P.MENU_ZONE], {1000 + i: {P.MENU_ZONE: z} for i, z in zones.items()}),
        'FnetVeinList': (['name'], {r: {'name': PLACE + r} for r in W.SITE_ROWS.values()}),
        'ITM_BeaconList': (['A'], {i: {} for i in range(1, 35)}),
        'FLD_ConditionList_Segment': ([W.SHARE_ZONE, W.SHARE_MIN], {
            i: {W.SHARE_ZONE: z, W.SHARE_MIN: least} for i, (z, least) in SHARES.items()}),
        'FLD_ConditionList_FNStat': ([W.PROBE_ROW], {
            i: {W.PROBE_ROW: W.SITE_ROWS[s] if s else 0} for i, s in PROBED.items()}),
        'FLD_QuestTask': ([c for o in OBJECTIVES for c in o], {
            1: {OBJECTIVES[1][0]: W.CONDITION_STEP, OBJECTIVES[1][1]: 901,
                OBJECTIVES[0][0]: 16, OBJECTIVES[0][1]: 900}}),       # another kind of objective: 900 is no condition
        'CHR_EnList': (['LvMax'], {i: {'LvMax': v} for i, v in enumerate((1, 1, 1, 5, 80, 90, 7))}),
        # ids 1 to 4: Primordia's category 1 (1 is its lucky one) and 2; 5 and 6: Noctilum's
        'ITM_CollectList': (['zoneID', 'category', 'panel'], {
            1: {'zoneID': 2, 'category': 1, 'panel': 1}, 2: {'zoneID': 2, 'category': 1},
            3: {'zoneID': 2, 'category': 2, 'panel': 1}, 4: {'zoneID': 2, 'category': 2},
            5: {'zoneID': 4, 'category': 1, 'panel': 1}, 6: {'zoneID': 4, 'category': 2}}),
        'collepediareward': (['zoneID', 'category', 'group'], {
            1: {'zoneID': 2, 'category': 1, 'group': 0}, 2: {'zoneID': 2, 'category': 1, 'group': 1},
            3: {'category': 1, 'group': 2}, 4: {'zoneID': 2, 'group': 3}, 5: {'zoneID': 4, 'category': 2, 'group': 0}}),
    })
    return sp


GAME = savegen.Game(F.tables(map_spec()))


def made(finished=(), level=10, story=3002, taken=(), asks=None, game=None, flags=(), **opts):
    """(state, the report's map) of world.apply on a state with these missions finished."""
    game = game or GAME
    st = savegen.State(game)
    st.party_level, st.story = level, story
    st.flags.update({(1, i): 1 for i in flags})
    st.flags.update({**{(2, 100 + m): 2 for m in finished}, **{(2, 100 + m): 1 for m in taken}})
    return st, W.apply(st, opts, game.t, asks and [('ask %d' % n, *a) for n, a in enumerate(asks)])


def shown(st):
    return {i - OPEN for (bits, i), v in st.flags.items() if bits == 1 and OPEN < i < OPEN + 100 and v}


def cleared(st):
    return {i - STAT for (bits, i), v in st.flags.items() if bits == 2 and STAT < i < STAT + 100 and v == 3}


def found(st):
    return {i - 6000 for (bits, i), v in st.flags.items() if bits == 1 and 6000 < i < 6148 + 900 and v and
            not K.REGION_FLAG < i <= K.REGION_FLAG + 21 and i < K.BOX_OPENED}


def regions(st):
    return {i - K.REGION_FLAG for (bits, i), v in st.flags.items() if bits == 1 and 0 < i - K.REGION_FLAG < 22 and v}


def boxes(st):
    return {i - K.BOX_OPENED: v for (bits, i), v in st.flags.items() if bits == 1 and 0 < i - K.BOX_OPENED < 50}


def probe(st, site):
    return st.data[K.FN_SITES + 3 * W.SITE_ROWS[site]]


class WorldCase(unittest.TestCase):
    def refused(self, *words, **opts):
        err = io.StringIO()
        with self.assertRaises(SystemExit) as e, contextlib.redirect_stderr(err):
            made(**opts)
        self.assertEqual(e.exception.code, 2)
        for w in words:
            self.assertIn(w, err.getvalue())


class SiteTest(WorldCase):
    def test_every_site_has_its_own_row_and_the_repeats_none(self):
        rows = list(W.SITE_ROWS.values())
        self.assertEqual((len(rows), len(set(rows))), (104, 104))
        self.assertFalse(set(rows) & {0, 47, 48, 71, 72, 73})
        self.assertEqual([W.SITE_ROWS[s] for s in (101, 105, 106, 107, 108, 121, 201, 225, 319, 320, 322, 401, 516)],
                         [1, 21, 5, 7, 6, 20, 22, 46, 69, 67, 70, 74, 109])

    def test_a_probe_shows_its_hex_and_the_six_around_it(self):
        st, _ = made(fn_sites='101')
        self.assertEqual(shown(st), BESIDE_101 | {SITE_HEX[101]})       # an even column
        st, _ = made(fn_sites='102')
        self.assertEqual(shown(st), BESIDE_102 | {SITE_HEX[102]})       # an odd one, half a row down

    def test_the_whole_zone_is_written(self):
        st, _ = made(fn_sites='101')
        zone = [OPEN + i for i in range(1, 13)] + [OPEN + UNUSED_HEX]
        self.assertTrue(all((1, f) in st.flags for f in zone))
        self.assertEqual((probe(st, 101), probe(st, 102)), (('u8', 1), ('u8', 0xFE)))
        self.assertEqual(st.flags[(1, 6000 + PLACE + W.SITE_ROWS[102])], 0)
        self.assertNotIn((1, OPEN + 20), st.flags)              # another zone's hex

    def test_a_probed_sites_place_and_region_are_found(self):
        st, _ = made(fn_sites='101')
        self.assertEqual(st.flags[(1, 6000 + PLACE + W.SITE_ROWS[101])], 1)
        self.assertEqual(regions(st), {2})
        self.assertEqual(regions(made(fn_sites='primordia=0')[0]), set())

    def test_zones_counts_and_kinds_of_probe(self):
        probes = lambda **o: {z: r['probes'] for z, r in made(**o)[1].items()}
        self.assertEqual(probes(fn_sites='primordia=1'), {2: {'101': 1}})
        self.assertEqual(probes(fn_sites='Primordia,102=17'), {2: {'101': 1, '102': 17}})
        self.assertEqual(probes(fn_sites='102=17,primordia'), {2: {'101': 1, '102': 17}})
        self.assertEqual(probes(fn_sites='4'), {4: {'201': 1}})

    def test_refused(self):
        self.refused('primordai', 'primordia', fn_sites='primordai')
        self.refused('122', fn_sites='122')
        self.refused('0 to 2', fn_sites='primordia=3')
        self.refused('0 to 34', fn_sites='101=35')
        self.refused('only takes no number', fn_sites='101,only=1')
        self.refused('all=3', fn_sites='all=3')
        self.refused('nla', fn_sites='nla')
        self.refused('zone 2 is named twice', fn_sites='primordia=1,2=2')
        self.refused('fn_sites: all fills every zone, so only single sites', fn_sites='all,primordia=1')
        self.refused('site 101 is named twice', fn_sites='101=3,0101=4')

    def test_a_layout_has_a_probe_for_every_site(self):
        self.assertEqual(set(LAYOUTS), {'balanced', 'mining', 'revenue'})
        for name, layout in LAYOUTS.items():
            self.assertEqual(list(layout), list(W.SITE_ROWS), name)
            self.assertLessEqual(set(layout.values()), {*range(2, 12), *range(14, 20), 22, 23, 26, 29}, name)
        first_and_last = {name: [layout[s] for s in (101, 121, 201, 225, 301, 322, 401, 420, 501, 516)]
                          for name, layout in LAYOUTS.items()}
        self.assertEqual(first_and_last, {'balanced': [19, 26, 9, 19, 29, 11, 9, 26, 10, 26],
                                          'mining': [7, 9, 8, 26, 29, 7, 11, 6, 11, 9],
                                          'revenue': [16, 11, 7, 19, 2, 14, 3, 9, 18, 2]})

    def test_a_layout_and_sites_named_beside_it(self):
        def probes(text):
            return {z: r['probes'] for z, r in made(fn_sites=text)[1].items() if r['probes']}
        self.assertEqual(probes('Mining'), {2: {'101': 7, '102': 7}, 4: {'201': 8}})
        self.assertEqual(probes('balanced'), {2: {'101': 19, '102': 6}, 4: {'201': 9}})
        for text in ('revenue,101=5,201=0', '101=5,201=0,revenue', '201=0,revenue,only,101=5'):
            self.assertEqual(probes(text), {2: {'101': 5, '102': 5}}, text)
        self.assertEqual(set(made(fn_sites='mining')[1]), set(W.CONTINENTS.values()))
        self.refused('mining=5', fn_sites='mining=5')
        self.refused('balanced', fn_sites='balancd')
        for text in ('mining,revenue', 'mining,all', 'mining,primordia=1', 'primordia=1,mining', '102,noctilum,mining'):
            self.refused('mining fills every zone, so only single sites', fn_sites=text)

    def test_a_site_belongs_to_the_zone_with_its_hex(self):
        spec = map_spec()
        spec[P.LOCATION_MENU][1][1000 + PLACE + W.SITE_ROWS[201]][P.MENU_ZONE] = 2      # its place is listed in another
        game = savegen.Game(F.tables(spec))
        st = savegen.State(game)
        st.party_level, st.story = 10, 3002
        report = W.apply(st, {'fn_sites': '201=5'}, game.t)
        self.assertEqual({z: r['probes'] for z, r in report.items()}, {4: {'201': 5}})
        self.assertEqual((probe(st, 201), regions(st)), (('u8', 5), {2}))

    def test_a_site_asked_to_stay_empty_does(self):
        for text in ('primordia,101=0', '101=0,primordia'):
            st, report = made(fn_sites=text, survey='primordia=100')
            self.assertEqual((report[2]['probes'], report[2]['probes_added']), ({'102': 1}, []))
            self.assertEqual(probe(st, 101), ('u8', W.NO_PROBE))
        # the survey skips it and takes the next one; a tyrant beside it is not beaten, the others are
        st, report = made(fn_sites='101=0', survey='primordia=10', tyrants='primordia')
        self.assertEqual((report[2]['probes_added'], cleared(st)), ([102], {10}))
        self.assertIn('map: tyrant segments not cleared, since no probe shows them and fn_sites keeps the sites beside '
                      'them empty: 2', st.notes)

    def test_only_keeps_exactly_the_sites_asked_for(self):
        for text in ('102=7,only', 'only,102=7'):
            st, report = made(fn_sites=text, survey='primordia=100,noctilum=50', tyrants=str(WEAK))
            self.assertEqual([(report[z]['probes'], report[z]['probes_added']) for z in (2, 4)],
                             [({'102': 7}, []), ({}, [])])
            self.assertEqual(cleared(st), {9, 10})
            self.assertTrue(any('zone 2 stops at' in n and n.endswith('or probes at sites kept empty')
                                for n in st.notes))
        # the continents not named are written too, so a played base save keeps no probe there
        for text, probes in (('102,only', {'102': 1}), ('only', {})):
            st, report = made(fn_sites=text)
            self.assertEqual({z: r['probes'] for z, r in report.items()}, {2: probes, 4: {}, 5: {}, 6: {}, 7: {}})
            self.assertEqual(probe(st, 201), ('u8', W.NO_PROBE))
        self.assertFalse(any('kept empty' in n for n in made(survey='primordia=100')[0].notes))
        self.assertFalse(any('not cleared' in n for n in made(tyrants='primordia,noctilum')[0].notes))


class SegmentTest(WorldCase):
    def test_a_missions_segment_is_cleared_with_the_mission_only(self):
        self.assertEqual(cleared(made(fn_sites='101')[0]), set())
        self.assertEqual(cleared(made([MISSION], fn_sites='101')[0]), {4})
        self.assertEqual(cleared(made(taken=[MISSION], fn_sites='101')[0]), set())
        self.assertEqual(cleared(made([STEP], fn_sites='101')[0]), {5})             # a step's own state
        self.assertEqual(cleared(made([MISSION], fn_sites='102')[0]), {4})          # its hex may be hidden

    def test_another_missions_or_events_segment_stays_the_base_saves(self):
        st, _ = made(survey='primordia=100')
        self.assertFalse({(2, STAT + i) for i in (4, 5, 6)} & set(st.flags))
        self.assertTrue({(2, STAT + i) for i in (1, 2, 3, 7, 8, 9, 10)} <= set(st.flags))

    def test_a_box_segment_and_its_box_go_together(self):
        st, report = made(survey='primordia=100')
        self.assertEqual(boxes(st), {BOX: 1, HARD_BOX: 0, LOCKED_BOX: 0, EASY_BOX: 1})
        self.assertEqual(report[2]['boxes_opened'], 2)
        self.assertIn(('map zone 2', 'treasure boxes opened, contents not granted: 2'), st.bypassed)
        self.assertEqual(boxes(made(fn_sites='101')[0]), dict.fromkeys((BOX, HARD_BOX, LOCKED_BOX, EASY_BOX), 0))

    def test_tyrants_of_a_zone_get_the_probes_that_show_them(self):
        st, report = made(tyrants='primordia')
        self.assertEqual(cleared(st), {2, 3, 10})
        self.assertEqual((report[2]['probes'], report[2]['probes_added']), ({'101': 1, '102': 1}, [101, 102]))
        self.assertLessEqual({2, 3, 10}, shown(st))
        self.assertIn('map: tyrant segments cleared: 3', st.notes)
        self.assertIn('map: zone 2 has further basic probes, to show the hexes it needs, at 101, 102', st.notes)

    def test_one_tyrant_and_a_probe_already_there(self):
        st, report = made(tyrants=str(WEAK), fn_sites='101=5')
        self.assertEqual((cleared(st), report[2]['probes'], report[2]['probes_added']), ({3}, {'101': 5}, []))
        self.assertEqual([st.flags[(2, STAT + i)] for i in (2, 10)], [0, 0])        # the others are not beaten
        self.refused('no segment', tyrants='1')
        self.refused('takes no number', tyrants='primordia=2')
        self.refused('primordia', tyrants='primrose')


    def test_a_tyrant_named_twice_counts_once(self):
        for text in ('primordia,%d' % WEAK, '%d,primordia' % WEAK, 'all,primordia'):
            st, _ = made(tyrants=text)
            self.assertIn('map: tyrant segments cleared: %d' % (4 if 'all' in text else 3), st.notes)
        self.assertEqual(sorted(made(tyrants='all')[1]), [2, 4, 5, 6, 7])
        st, _ = made(tyrants='primordia,%d' % WEAK, fn_sites='101=0')
        self.assertTrue(any(n.startswith('map: tyrant segments not cleared') and n.endswith(': 2') for n in st.notes))

    def test_a_mission_in_progress_has_its_segment_open(self):
        self.assertEqual(made(taken=[MISSION], fn_sites='101')[0].flags[(2, STAT + 4)], 0)
        self.assertNotIn((2, STAT + 4), made(fn_sites='101')[0].flags)

    def test_the_note_counts_tyrants_only(self):
        self.assertIn('map: tyrant segments cleared: 3', made([MISSION], tyrants='primordia')[0].notes)
        self.assertIn('map: tyrant segments cleared: 4', made(tyrants='noctilum', survey='primordia=100')[0].notes)
        self.assertFalse(any('tyrant' in n for n in made([MISSION], fn_sites='101')[0].notes))

    def test_a_box_row_that_is_also_a_finished_missions_id(self):
        self.assertEqual(made([BOX], fn_sites='101')[0].flags[(2, STAT + 1)], 0)


class SurveyTest(WorldCase):
    """Primordia has 2 sites of 1 point and 10 segments of 1 + 4: 52 points."""

    def test_the_rate_counts_shown_and_cleared(self):
        self.assertEqual(made(fn_sites='101')[1][2]['rate'], 13.46)                 # 1 + 6 of 52, cut, not rounded
        self.assertEqual(made([MISSION], fn_sites='101')[1][2]['rate'], 21.15)      # + 4
        self.assertEqual(made([MISSION], fn_sites='primordia=0')[1][2]['rate'], 7.69)

    def test_it_goes_no_further_than_it_has_to(self):
        for percent, want in ((0, set()), (13, set()), (14, {1}), (21, {1}), (22, {1, 3}), (28, {1, 3})):
            st, report = made(survey='primordia=%d' % percent)
            self.assertEqual(cleared(st), want, percent)
            self.assertGreaterEqual(report[2]['rate'], percent)
            self.assertEqual(report[2]['asked'], percent)

    def test_boxes_then_tyrants_up_to_the_level_then_the_next_site(self):
        self.assertEqual(made(survey='primordia=30')[1][2]['probes_added'], [101, 102])
        self.assertEqual(cleared(made(survey='primordia=45')[0]), {1, 3, 9})
        self.assertEqual(cleared(made(survey='primordia=48')[0]), {1, 2, 3, 9})     # the lower tyrant above the level
        self.assertEqual(cleared(made(survey='primordia=22', level=80)[0]), {1, 3})     # the weaker tyrant first
        st, report = made(survey='primordia=30', level=80)
        self.assertEqual((cleared(st), report[2]['probes_added']), ({1, 2, 3}, [101]))

    def test_it_starts_from_the_probes_asked_for(self):
        _, report = made(survey='primordia=15', fn_sites='102=7')
        self.assertEqual((report[2]['probes'], report[2]['probes_added']), ({'102': 7}, []))

    def test_a_share_that_needs_more_missions_stops_short_and_says_so(self):
        st, report = made(survey='primordia=100')
        self.assertEqual(cleared(st), {1, 2, 3, 9, 10})
        self.assertEqual(report[2]['rate'], 61.53)
        self.assertTrue(any('zone 2 stops at 61.53% (100% asked)' in n for n in st.notes))
        self.assertFalse(any('stops' in n for n in made(survey='primordia=60')[0].notes))

    def test_a_city_district_shows_every_hex_and_counts_clears_only(self):
        st, report = made([MISSION], survey='16=10')
        self.assertEqual((shown(st), cleared(st), report[16]['rate'], boxes(st)),
                         ({21, 22, 23}, {21}, 50.0, {CITY_BOX: 0}))
        self.assertEqual(cleared(made(survey='16=50')[0]), {22})
        self.assertEqual(made(survey='16=0')[1][16]['rate'], 0.0)       # shown hexes of a district earn nothing
        self.assertEqual(cleared(made([MISSION], survey='16=50')[0]), {21})         # there already: no box opened
        self.assertEqual(regions(st), set())
        self.refused('from the end of chapter 2 on', survey='16=10', story=3001)
        self.refused('from the end of chapter 2 on', survey='nla=10', story=2001)
        self.assertEqual(made(survey='Primordia=10', story=2001)[1][2]['asked'], 10)

    def test_the_story_missions_hex_counts_once_none_is_left(self):
        spec = map_spec()
        spec['SEG_ScorePoint'][1][3] = {'type': 3, 'nla_Clear': 1}
        game = savegen.Game(F.tables(spec))
        for story, flags, rate in ((15025, (), 0.0), (15026, (), 33.33), (15027, (), 33.33), (12023, (41200,), 33.33)):
            st, report = made(survey='16=0', story=story, flags=flags, game=game)
            self.assertEqual((report[16]['rate'], report[16]['segments_cleared']), (rate, 0), (story, flags))
        st, report = made(survey='16=30', story=15026, game=game)
        self.assertEqual((cleared(st), boxes(st)), (set(), {CITY_BOX: 0}))     # there already

    def test_rewards_reached_are_marked_claimed(self):
        st, _ = made(survey='primordia=60')
        self.assertEqual(st.data_or, {K.REWARD_CLAIMED + 1: 1 << 1})                # flag 9; not 10, 11 or the empty row
        self.assertIn(('survey', 'rewards marked claimed, not granted: 1'), st.bypassed)
        self.assertEqual(made(fn_sites='201,101')[0].data_or, {K.REWARD_CLAIMED + 1: 1 << 1 | 1 << 3})
        self.assertEqual(made(fn_sites='primordia=0')[0].data_or, {})

    def test_refused(self):
        self.refused('0 to 100', survey='primordia=101')
        self.refused('0 to 100', survey='primordia')
        self.refused('zone', survey='volitaris=5')
        self.refused('given twice', survey='primordia=5,Primordia=6')


class PlaceTest(WorldCase):
    def test_zones_and_kinds(self):
        for text, want, zones in (('all', {1, 2, 3, 4, 5, 6}, {2, 4, 21}), ('primordia', {1, 2, 3, 4}, {2}),
                                  ('landmark', {1, 5, 6}, {2, 4, 21}), ('primordia,viewpoint,Area', {3, 4}, {2}),
                                  ('21', {6}, {21}), ('noctilum,primordia,landmark', {1, 5}, {2, 4})):
            st, report = made(landmarks=text)
            self.assertEqual((found(st), regions(st), report), (want, zones, {}), text)
        self.refused('landmark', landmarks='landmarc')
        self.refused('takes no number', landmarks='primordia=2')

    def test_an_unprobed_site_leaves_other_places_alone(self):
        self.assertEqual(found(made(landmarks='all', fn_sites='101')[0]), {1, 2, 3, 4, 5, 6, PLACE + W.SITE_ROWS[101]})


class CollectopediaTest(WorldCase):
    def marks(self, text):
        st, _ = made(collectopedia=text)
        on = {i for (bits, i), v in st.flags.items() if v}
        return {i - K.COLLECT_REGISTERED for i in on if i <= K.COLLECT_REWARDED}, {
            i - K.COLLECT_REWARDED for i in on if i > K.COLLECT_REWARDED}, st

    def test_rewards_follow_the_sets(self):
        for text, ids, rewards in (('2', {2}, set()), ('1', {1}, {1}), ('1,2', {1, 2}, {1, 2}),
                                   ('1,2,5', {1, 2, 5}, {1, 2, 3}), ('primordia', {1, 2, 3, 4}, {1, 2, 4}),
                                   ('all', {1, 2, 3, 4, 5, 6}, {1, 2, 3, 4}), ('6', {6}, set())):
            got = self.marks(text)
            self.assertEqual(got[:2], (ids, rewards), text)
            self.assertEqual(got[2].bypassed, [('collectopedia', 'rewards marked claimed, not granted: %d' %
                                                             len(rewards))] if rewards else [])

    def test_refused(self):
        self.refused('1 to 6', collectopedia='7')
        self.refused('primordia', collectopedia='primorda')


def share(row):
    return W.SHARE, row


def site(row):
    return W.PROBE, row


def filled(st):
    return {s: st.data_fill[K.FN_SITES + 3 * r] for s, r in W.SITE_ROWS.items() if K.FN_SITES + 3 * r in st.data_fill}


class GateTest(WorldCase):
    """What chapters and missions ask of the map. Primordia has 52 points, Noctilum 6 (a site and a tyrant)."""

    def test_a_probe_the_story_names(self):
        st, report = made(asks=[site(1), site(2), site(1)])
        self.assertEqual((filled(st), st.data), ({102: 1, 201: 1}, {}))
        self.assertEqual(report['gates'], {'probes': {'102': ['ask 0', 'ask 2'], '201': ['ask 1']}, 'shares': [],
                                           'seen': {}})
        self.assertEqual((shown(st), cleared(st)), ({12, 13, 20} | BESIDE_102, set()))
        self.assertEqual(found(st), {PLACE + W.SITE_ROWS[s] for s in (102, 201)})
        self.assertIn('map: the story asks for a probe at 102, 201', st.notes)
        self.assertEqual(st.bypassed, [])

    def test_a_share_takes_tyrants_up_to_the_level_then_the_next_site(self):
        for row, level, probes, tyrants in ((6, 10, {101}, set()), (7, 10, {101}, {3}), (1, 10, {101}, {3}),
                                            (1, 0, {101, 102}, set()), (4, 10, set(), set()),
                                            (4, 80, set(), set()), (7, 80, {101}, {3})):
            st, report = made(level=level, asks=[share(row)])
            self.assertEqual((set(filled(st)), cleared(st)), (probes, tyrants), (row, level))
            self.assertEqual(boxes(st), {})
            asked = SHARES[row][1] / 100
            rate = report['gates']['shares'][0]['rate']
            self.assertEqual(report['gates']['shares'], [{'why': 'ask 0', 'zone': 2, 'asked': asked, 'rate': rate}])
            if probes:
                self.assertEqual((report[2]['rate'], rate >= asked, st.bypassed), (rate, True, []))
            else:                                           # out of reach: the zone isn't written at all
                self.assertEqual((set(report), st.flags, st.data), ({'gates'}, {}, {}))
                self.assertEqual(st.bypassed, [('ask 0', 'surveyed share')])
        self.assertEqual(cleared(made(level=90, asks=[site(1), share(9)])[0]), {2, 3, 10})   # after the last site too

    def test_a_share_out_of_reach_leaves_the_map_as_it_was(self):
        st, report = made([MISSION], asks=[share(4), site(1)])
        self.assertEqual((filled(st), cleared(st), report[2]['probes_added']), ({102: 1}, {4}, []))
        self.assertEqual(st.bypassed, [('ask 0', 'surveyed share')])
        self.assertIn('map: ask 0 asks for 90% of zone 2: 17.30% (out of reach without treasure boxes; --survey opens '
                      'those too)', st.notes)
        self.assertEqual(set(made(asks=[share(10)])[1]), {'gates'})
        st, report = made(asks=[share(4), share(8)])                # the zone raised later: the rate it ends at
        self.assertEqual(report['gates']['shares'][0]['rate'], report[2]['rate'])
        st, report = made(asks=[share(10), share(1)])               # all of Mira out of reach: one zone's share stays
        self.assertEqual((set(filled(st)), cleared(st)), ({101}, {3}))

    def test_the_same_ask_twice_counts_once(self):
        st = savegen.State(GAME)
        st.party_level, st.story = 10, 3002
        gates = W.apply(st, {}, GAME.t, [('step', *share(1)), ('step', *site(1))] * 2)['gates']
        self.assertEqual((len(gates['shares']), gates['probes']), (1, {'102': ['step']}))

    def test_the_rate_reported_is_the_one_it_ends_at(self):
        _, report = made(asks=[share(1), share(3)])
        self.assertEqual([s['rate'] for s in report['gates']['shares']], [30.76, 5.82])

    def test_the_probe_every_save_has(self):
        self.assertEqual(F.SEEN, (116, 2007))
        with mock.patch.multiple(W, SEEN_SITE=102, SEEN_FROM=2007):
            st, report = made(story=2007, asks=[])
            self.assertEqual((filled(st), shown(st)), ({102: 1}, {12} | BESIDE_102))
            self.assertEqual(report['gates'], {'probes': {}, 'shares': [], 'seen': {'102': 'in every save compared'}})
            self.assertTrue(any('a probe at 102, as in every save compared from story 2007 on' in n for n in st.notes))
            self.assertEqual(made(story=2006, asks=[])[1], {})
            self.assertEqual(made(story=2007)[1], {})                                       # the gates off
            self.assertEqual(made(asks=[site(1)])[1]['gates']['seen'], {})                  # asked for already
            st, report = made(asks=[], fn_sites='101=7')
            self.assertEqual((filled(st), report[2]['probes'], report['gates']['seen']), ({}, {'101': 7}, {}))

    def test_a_steps_conditions_count_once_it_is_finished(self):
        tasks, why = GAME.t.by_id('FLD_QuestTask'), 'mission %d step row %d' % (SHARE_MISSION, SHARE_MISSION + 1)
        for state, want in ((0, []), (1, []), *((n, [(why, W.SHARE, 2), (why, W.PROBE, 2)]) for n in (2, 3))):
            st = savegen.State(GAME)
            st.flags[(2, 150)] = state
            self.assertEqual(W.finished_asks(st, tasks), want)
        st = savegen.State(GAME)
        st.done = {OFFERED: 'asked', SHARE_MISSION: 'asked'}            # GameCondition is State.require_mission's
        self.assertEqual(W.finished_asks(st, tasks), [('mission %d offer' % OFFERED, W.PROBE, 2)])

    def test_all_of_mira_is_the_average_and_the_lowest_continent_goes_first(self):
        st, report = made(asks=[share(3)])                  # 5% of 11 zones: 55 in all
        self.assertEqual((set(filled(st)), cleared(st)), ({101, 102, 201}, {3}))
        self.assertEqual((report[2]['rate'], report[4]['rate']), (30.76, 33.33))
        self.assertEqual(report['gates']['shares'][0]['zone'], 'all')
        self.assertEqual(report['gates']['shares'][0]['rate'], 5.82)        # 64.09 / 11, cut as in the game
        self.assertEqual(set(report) - {'gates'}, set(W.HEX_TABLES))
        st, _ = made(asks=[share(8)])                       # 33 in all: one probe each, and no tyrant
        self.assertEqual((set(filled(st)), cleared(st)), ({101, 201}, set()))
        self.assertEqual(set(made(story=2007, asks=[share(3)])[1]) - {'gates'}, set(W.CONTINENTS.values()))

    def test_the_shares_of_one_zone_go_before_all_of_mira(self):
        _, report = made(asks=[share(3), share(2), share(1)])
        self.assertEqual([s['why'] for s in report['gates']['shares']], ['ask 1', 'ask 2', 'ask 0'])

    def test_a_district_has_no_step(self):
        st, report = made(asks=[share(5)])
        self.assertEqual((set(report), st.bypassed), ({'gates'}, [('ask 0', 'surveyed share')]))
        self.assertEqual(made([MISSION], asks=[share(5)])[0].bypassed, [])
        early = made(story=2007, asks=[share(5)])
        self.assertEqual((early[0].bypassed, set(early[1])), ([('ask 0', 'surveyed share')], {'gates'}))

    def test_a_total_or_an_unknown_row_is_reported(self):
        st, _ = made(asks=[site(3), site(99), share(99)])
        self.assertEqual(st.bypassed, [('ask 0', 'FrontierNav total'), ('ask 1', 'FN site'),
                                       ('ask 2', 'surveyed share')])
        self.assertEqual((st.data_fill, st.flags), ({}, {}))

    def test_nothing_the_base_save_has_is_lowered_or_claimed(self):
        st, report = made([MISSION], asks=[share(1), site(2)])
        self.assertTrue(all(st.flags.values()))
        self.assertEqual((st.data, st.data_or), ({}, {}))           # its survey rewards are still to collect
        self.assertTrue(report[2]['raised_only'] and report[4]['raised_only'])
        lines = st.lines()
        self.assertIn('data:%x:u8?=1' % (K.FN_SITES + 3 * W.SITE_ROWS[201]), lines)

    def test_the_options_win(self):
        st, report = made(asks=[share(1), site(1), site(2)], fn_sites='101=7')
        self.assertEqual((report[2]['probes'], filled(st)), ({'101': 7}, {201: 1}))
        self.assertEqual(st.bypassed[:2], [('ask 1', 'FN site'), ('ask 0', 'surveyed share')])
        self.assertNotIn('raised_only', report[2])
        self.assertTrue(any(n.endswith('% (not raised where the map options name the zone: 2)') for n in st.notes))
        self.assertEqual(probe(st, 102), ('u8', W.NO_PROBE))
        self.assertEqual(made(asks=[site(1)], fn_sites='102=5')[1]['gates']['probes'], {'102': ['ask 0']})
        st, report = made(asks=[site(1), site(2), share(1)], fn_sites='mining,101=5')      # a layout is every zone
        self.assertEqual((report[2]['probes'], report[4]['probes'], st.data_fill), ({'101': 5, '102': 7}, {'201': 8}, {}))
        self.assertEqual(set(report['gates']['probes']), {'102', '201'})
        st, _ = made(asks=[share(3), site(2)], fn_sites='101,only')
        self.assertEqual((st.data_fill, [b[1] for b in st.bypassed[:2]]), ({}, ['FN site', 'surveyed share']))
        self.assertTrue(any(n.endswith('name the zone: 2, 4, 5, 6, 7)') for n in st.notes))


class StateTest(unittest.TestCase):
    """Through the command line: options, recipe keys, the report, and nothing without them."""

    def run_state(self, *args, recipe=None):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            (d / 'c.bdat').write_bytes(F.bdat_bytes(map_spec()))
            if recipe:
                (d / 'r.json').write_text(json.dumps(recipe))
                args += ('--recipe', str(d / 'r.json'))
            with contextlib.redirect_stderr(io.StringIO()):
                savegen.main(['--bdat', str(d / 'c.bdat'), 'state', *args, '--out', str(d / 'o.txt'), '--report',
                              str(d / 'r.out')])
            return (d / 'o.txt').read_text().splitlines(), json.loads((d / 'r.out').read_text())

    def test_a_recipe_and_the_options_write_the_same(self):
        by_option = self.run_state('--after', '2', '--missions', str(MISSION), '--fn-sites', 'primordia=1,201=3',
                                   '--survey', 'primordia=15', '--landmarks', 'area', '--tyrants', '6',
                                   '--collectopedia', '1')
        by_recipe = self.run_state(recipe={
            'after': '2', 'missions': [MISSION], 'fn_sites': {'primordia': 1, '201': 3}, 'survey': {'primordia': 15},
            'landmarks': ['area'], 'tyrants': [6], 'collectopedia': [1]})
        self.assertEqual(by_option, by_recipe)
        lines, report = by_option
        self.assertIn('flag:2:%d=3' % (STAT + 4), lines)        # the mission done by this state clears its segment
        self.assertIn('data:%x:u8=3' % (K.FN_SITES + 3 * W.SITE_ROWS[201]), lines)
        self.assertEqual(report['map']['4'], {'rate': 100.0, 'probes': {'201': 3}, 'probes_added': [],
                                              'segments_cleared': 1, 'boxes_opened': 0})

    def test_gates(self):
        sel = ('--after', '2', '--missions', str(SHARE_MISSION), '--level', '10')
        lines, report = self.run_state(*sel)
        gates, why = report['map']['gates'], 'mission %d' % SHARE_MISSION
        step = 'mission %d step row %d' % (SHARE_MISSION, SHARE_MISSION + 1)
        self.assertEqual(gates['probes'], {'102': [why], '201': [step]})
        self.assertEqual([(s['why'], s['zone']) for s in gates['shares']],
                         [(step, 4), (why, 2)])
        self.assertIn('data:%x:u8?=1' % (K.FN_SITES + 3 * W.SITE_ROWS[102]), lines)
        self.assertFalse([b for b in report['bypassed'] if why in b])
        off_lines, off = self.run_state(*sel, '--gates', 'off')
        self.assertEqual((off['map'], [b for b in off['bypassed'] if why in b]),
                         ({}, ['%s: FN site' % why, '%s: surveyed share' % why]))
        self.assertEqual([x for x in lines if x in set(off_lines)], off_lines)      # the same, with the map's added
        lines, report = self.run_state(*sel, '--fn-sites', 'mining', '--tyrants', 'noctilum', '--survey', 'primordia=1')
        self.assertEqual(report['map']['gates']['probes'], gates['probes'])     # the map options leave the gates on
        self.assertEqual({z: report['map'][z]['probes'] for z in '24'}, {'2': {'101': 7, '102': 7}, '4': {'201': 8}})
        recipe = {'after': '2', 'missions': [SHARE_MISSION], 'level': '10', 'gates': 'off'}
        self.assertEqual(self.run_state(recipe=recipe), (off_lines, off))
        with self.assertRaises(SystemExit):
            self.run_state(recipe={'after': '2', 'gates': 'maybe'})

    def test_without_the_options_nothing_of_the_map_is_written(self):
        lines, report = self.run_state('--after', '2')
        self.assertEqual(report['map'], {})
        plain = lines
        st, _ = made(landmarks='all', fn_sites='101', tyrants='noctilum', collectopedia='all')
        self.assertFalse({('flag:%d:%d' % k) for k in st.flags} & {x.split('=')[0] for x in plain})


class ListTest(WorldCase):
    def test_a_list_of_nothing_finds_nothing(self):
        for key in W.KEYS:
            st, report = made(**{key: ' , '})
            self.assertEqual((found(st), regions(st), report), (set(), set(), {}), key)

    def test_survey_names_a_zone_once(self):
        for text in ('primordia=50,2=10', 'nla=0,16=5', '16=5,nla=0'):
            self.refused('is named twice', survey=text)

    def test_nla_is_every_district(self):
        self.assertEqual(set(made(survey='nla=0')[1]), set(W.NLA))

    def test_a_rate_above_the_one_asked_is_noted(self):
        above = [n for n in made(survey='primordia=5', fn_sites='101')[0].notes if 'without the survey' in n]
        self.assertEqual(above, ['map: zone 2 is at 13.46% (5% asked) without the survey: missions, probes and tyrants '
                                 'of the state'])
        self.assertFalse(any('without the survey' in n for n in made([MISSION], survey='16=50')[0].notes))
        self.assertFalse(any('without the survey' in n for n in made(survey='primordia=5')[0].notes))


class NoOptionTest(WorldCase):
    def test_nothing_is_read_or_written(self):
        st = savegen.State(GAME)
        st.flags[(1, 6001)] = 1
        self.assertEqual(W.apply(st, dict.fromkeys(W.KEYS), None), {})
        self.assertEqual((st.flags, st.data, st.data_or, st.notes), ({(1, 6001): 1}, {}, {}, []))


if __name__ == '__main__':
    unittest.main()
