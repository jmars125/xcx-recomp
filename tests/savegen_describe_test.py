"""A save or a log described as a recipe (tools/savegen/describe.py) on made-up tables, scripts and saves: no game data.

    python tests/savegen_describe_test.py -v

The story and the missions are those of savegen_points_test.py, the map that of savegen_world_test.py. A save is what
savegen_compare_test.py's FakeGame holds after the lines of a made state, with what a player would have done on top; a
log is that save's state lines, written here as runtime/state_log.c writes them.
"""
import contextlib
import io
import json
import re
import struct
import sys
import unittest
import zipfile
import zlib
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import savegen_fixture as F  # noqa: E402
import savegen_compare_test as CT  # noqa: E402
import savegen_missions_test as MT  # noqa: E402
import savegen_points_test as PT  # noqa: E402
import savegen_world_test as WT  # noqa: E402
import classes  # noqa: E402
import describe  # noqa: E402
import gameconst as K  # noqa: E402
import learn  # noqa: E402
import points  # noqa: E402
import savegen  # noqa: E402
import world as W  # noqa: E402

MAP_TABLES = ('SEG_NormalList', *W.HEX_TABLES.values(), 'SEG_ScorePoint', 'SEG_ExploreReward', W.BOXES,
              'FLD_ConditionList_Segment', 'FLD_ConditionList_FNStat', 'CHR_EnList', 'ITM_CollectList', 'FnetVeinList',
              'collepediareward', 'ITM_BeaconList', WT.P.LOCATIONS, WT.P.LOCATION_MENU)
CHARACTER, SIZE = 0xF8, 0x7F8
LEVEL, CLASS, RANK, HEARTS = 0x7A, 0x2F0, 0x2F4, 0x7B2
PARTY, FUNDS, DIVISION, SITES = 0x1B5DC, 0x1B5CC, 0x79ACC, K.FN_SITES
TWIN, TWIN2 = 830, 840          # missions that share their state with mission 810; the second one its step's state too
LINK, LINK_FLAG = 1, 77
RECORDS = (LEVEL, 8), (CLASS, 8), (0x7B0, 4), (0x7F4, 4)     # what a log has of a character
CLEAR = 3500                    # a map segment's flag: + its row
NAME = 'Zyxwv'                  # a player's name, in the save, the log and the folder


def spec():
    sp = PT.spec()
    world = WT.map_spec()
    sp.update({t: world[t] for t in MAP_TABLES})
    for t in WT.P.LOCATIONS, W.BOXES:
        sp[t][0].append(MT.M.TEXT_COL)                      # their names, all empty
    quest = sp['FLD_questlist'][1]
    for i, r in sp['SEG_NormalList'][1].items():
        r['flg_evt_stat'] = CLEAR + i                        # inside the 2-bit array
    quest[TWIN].update({K.MISSION_INDEX: MT.STATE + 810, 'next_quest_a': TWIN + 1})
    quest[TWIN + 1] = {'prt_quest_id': TWIN, K.STEP_INDEX: MT.STATE + TWIN + 1}
    quest[TWIN2].update({K.MISSION_INDEX: MT.STATE + 810, 'next_quest_a': TWIN2 + 1})
    quest[TWIN2 + 1] = {'prt_quest_id': TWIN2, K.STEP_INDEX: MT.STATE + 815}
    quest[810]['next_quest_a'] = 815                        # a step of its own
    quest[815] = {'prt_quest_id': 810, K.STEP_INDEX: MT.STATE + 815}
    suit = {'CC31335A': 2, '23EF6075': 1, 'F662067D': 1}            # a body piece that covers the legs' place
    sp['AMR_PcList'] = (['CC31335A', '2C4E362F', '23EF6075', 'CE09AD79', 'F662067D', '3CA97182'], {
        40: {'CC31335A': 2}, 41: {'CC31335A': 2}, 42: suit, 43: {'CC31335A': 4}})
    sp['WPN_PcList'] = ([*sp['WPN_PcList'][0], '4EAEE32C'], {18: {'4EAEE32C': 1}, 21: {'4EAEE32C': 2}})
    sp['AMR_DlList'] = (['CC31335A'], {7: {'CC31335A': 1}})
    sp['WPN_DlList'] = (['A'], {6: {}, 8: {}})
    # the second frame has a smaller tank, and parts
    sp['DEF_DlList'] = ([describe.DEF_FRAME, *describe.SKELL_ARMOR, *describe.SKELL_WEAPONS], {
        51: {describe.DEF_FRAME: 7},
        52: {describe.DEF_FRAME: 9, describe.SKELL_ARMOR[0]: 7, describe.SKELL_WEAPONS[0]: 8,
             describe.SKELL_WEAPONS[1]: 8, describe.SKELL_WEAPONS[2]: 6}})
    sp['CHR_DlList'][1][9] = {**sp['CHR_DlList'][1][7], describe.savegen.grants.CHR_FUEL: 1000}
    for table, ids in (('ITM_MaterialList', (5, 6, 8, 9)), ('ITM_RareRscList', (3,)), ('ITM_BattleItem', (1, 77))):
        sp[table] = (['A'], {i: {} for i in ids})
    sp['ITM_PreciousList'] = (['A'], {i: {} for i in (5, 6, 8, K.LICENSE_ITEM)})
    sp['CHR_ClassInfo'] = ([*describe.fields.PROMOTIONS, 'MaxLevel'], {
        **{i: {'MaxLevel': 10} for i in range(1, 39)}, 1: {'promotion_A': 2, 'promotion_B': 3, 'MaxLevel': 10},
        2: {'promotion_A': 4, 'MaxLevel': 15}, 4: {'MaxLevel': 20}})
    learn = [*classes.LEARN_ARTS, *classes.LEARN_SKILLS]
    for i in range(1, 39):
        sp['CHR_Class%02dGrowth' % i] = (learn, {r: {} for r in range(1, 21)})
    sp['DEF_PcList'][0].extend(classes.START_ARTS.values())
    sp['npc_relatelist'] = (['flagname', *F.relations.PEOPLE], {LINK: {'flagname': LINK_FLAG}})
    F.quest_cond(sp, 960, (710, 2, 2))
    F.cond(sp, 960, (2, 960))
    F.put(sp, 'MNU_MemberChange', 6, in_cond=960)           # Frye comes with mission 710
    return sp


def base62(data):
    digits = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz'
    out = ''
    for (v,) in struct.iter_unpack('<I', data + b'\0' * (-len(data) % 4)):
        out += ''.join(digits[v // 62 ** k % 62] for k in range(5, -1, -1))
    return out


def log_lines(d, t=5.0, why='load', *changes, live=b'ma0101', clock=754, spot=10):
    """A save's snapshot as runtime/state_log.c writes it, and changes after it: (time, bits, index, old, new)."""
    parts = [(CHARACTER + k * SIZE + at, n) for k in range(23) for at, n in RECORDS]
    parts += [(0x1B38C, 0x240), (FUNDS, 48), (DIVISION, 4), (0x95560, 16), (CT.LIST, 400), (CT.COUNT, 4)]
    raw = b'XSL1' + struct.pack('<I', 0x7800) + d[CT.STORE:CT.STORE + 0x7800]
    for at, n in parts:
        raw += struct.pack('<II', at, n) + d[at:at + n]
    raw += struct.pack('<II4f8s', 0xFFFFFFF0, 24, spot, 20, 30, clock, live)
    z = zlib.compressobj(9, zlib.DEFLATED, -15)
    data = z.compress(raw) + z.flush()
    text, cut = base62(data), 1800
    pieces = [text[i:i + cut] for i in range(0, len(text), cut)]
    out = ['[host] state-store: v1 %d %08x %d/%d %s (%s, t=%.1f)' % (
        len(data), zlib.crc32(data), i, len(pieces), p, why, t) for i, p in enumerate(pieces, 1)]
    return out + ['[host] state-change: t=%.1f %d:%d %d>%d' % c for c in changes]


def once(read):
    """`read(ms, *what)` that keeps what it read, for the one fake game of these tests."""
    have = {}

    def reader(ms, *what):
        if what not in have:
            have[what] = read(ms, *what)
        return have[what]
    return reader


class DescribeCase(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = MT.tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.dir = Path(tmp.name) / NAME
        cls.dir.mkdir()
        cls.folder = F.fake_game(cls.dir / 'game', spec(), {'bdat/us/common_ms.bdat': MT.text(MT.NAMES), **PT.FILES})
        cls.game = savegen.Game(savegen.Tables(cls.folder))
        # Each state is made from scratch: read the one game's scripts once, or most of the time goes there.
        for module, name in (points, 'read_script'), (learn, 'scenes'):
            patch = mock.patch.object(module, name, once(getattr(module, name)))
            patch.start()
            cls.addClassCleanup(patch.stop)

    def made(self, *args):
        """(the state of a `state` command, a fake game that has loaded it)."""
        a = savegen.build_parser().parse_args(['--game', self.folder, 'state', *args])
        with contextlib.redirect_stderr(io.StringIO()):
            st = savegen.make_state(self.game, a)
        return st, CT.FakeGame().load('\n'.join(st.lines()), '\n'.join(st.grants))

    def describe(self, game, mission=None):
        """The Description of a fake game's save."""
        d = bytes(game.d)
        with contextlib.redirect_stderr(io.StringIO()):
            return describe.Description(self.game, self.folder, describe.from_dump(d, 'last'), d, mission)

    def same(self, *args, mission=None):
        """A made state, described and made again, has the same flags. Returns the description."""
        st, game = self.made(*args)
        d = self.describe(game, mission)
        self.assertEqual(d.state.story, st.story)
        kept = lambda s: {k: v for k, v in s.flags.items() if v}
        self.assertEqual(kept(d.state), kept(st), d.recipe)
        self.assertEqual(d.counts['other'], 0)
        for line in d.left:
            self.assertNotRegex(line, 'the save is at story|the state has|has more of|no state has|played again')
        return d

    def command(self, path, *args):
        """(exit code, the recipe or None, stdout, stderr) of describe.main."""
        out, err, code, to = io.StringIO(), io.StringIO(), 0, self.dir / 'recipe.json'
        to.unlink(missing_ok=True)
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            try:
                describe.main(['--game', self.folder, str(path), '--out', str(to), *args])
            except SystemExit as e:
                code = e.code
        return code, json.loads(to.read_text()) if to.exists() else None, out.getvalue(), err.getvalue()

    def refused(self, path, *args):
        code, recipe, out, err = self.command(path, *args)
        self.assertEqual((code, recipe, out), (2, None, ''), err)
        self.assertEqual(err.count('savegen: '), 1, err)
        return err

    def file(self, name, data):
        path = self.dir / name
        path.write_bytes(data if isinstance(data, (bytes, bytearray)) else '\n'.join(data).encode())
        return path


class StoryTest(DescribeCase):
    def test_the_end_of_each_kind_of_chapter(self):
        for after in '0', '1', '2', '3', '4', '8', '12', '13.1', '13.3':
            with self.subTest(after):
                self.assertEqual(self.same('--after', after).recipe['after'], after)

    def test_what_opens_the_next_chapter_is_not_done_unasked(self):
        d = self.same('--after', '4', '--next', 'off')
        self.assertFalse(d.save.value(2, MT.STATE + 800))
        self.assertTrue(self.same('--after', '4').save.value(2, MT.STATE + 800))

    def test_how_much_of_the_save_the_state_gives(self):
        st, game = self.made('--after', '5')
        c = self.describe(game).counts
        self.assertEqual((c['given'], c['other']), (c['save'], 0))
        seen = next(i for (bits, i), v in st.flags.items() if bits == 1 and i >= K.SCENE_SEEN and v)
        game.flag(1, seen, 0)                   # a scene of chapter 5 it did not play
        game.flag(32, 900, 5)                   # a value no state has
        d = self.describe(game).counts
        self.assertEqual(d, {**c, 'given': c['given'] - 1, 'other': 1, 'not_in_save': 1})

    def test_a_value_the_state_has_otherwise(self):
        """It is not one the state gives."""
        st, game = self.made('--after', '5')
        whole = self.describe(game).counts['save']
        index = next(i for (bits, i), v in sorted(st.flags.items()) if bits == 2 and v == 2)
        game.flag(2, index, 1)
        d = self.describe(game)
        self.assertEqual(d.wrong['flag:2:%d' % index], (1, 2))
        self.assertEqual((d.counts['save'], d.counts['given']), (whole, whole - 1))

    def test_a_value_the_state_has_at_zero(self):
        """It counts as different where the save has something."""
        st, game = self.made('--after', '5')
        bits, i = next(k for k, v in sorted(st.flags.items()) if v == 0)
        game.flag(bits, i, 1)
        d = self.describe(game)
        self.assertEqual((d.counts['other'], d.counts['not_in_save']), (1, 0))
        self.assertEqual(d.wrong['flag:%d:%d' % (bits, i)], (1, 0))

    def test_chapter_13_again(self):
        _, game = self.made('--after', '13.1')
        self.assertFalse([x for x in self.describe(game).left if 'played again' in x])
        game.flag(1, 41200, 1)
        self.assertIn('the game was finished before, and chapter 13 is being played again', self.describe(game).left)

    def test_a_cleared_game(self):
        """It is at the story value chapter 12 ends at; only its flag tells them apart."""
        _, game = self.made('--after', '13.3')
        self.assertEqual(self.describe(game).recipe['after'], '13.3')
        game.flag(1, 41200, 0)
        self.assertEqual(self.describe(game).recipe['after'], '12')

    def test_points_inside_a_chapter(self):
        at = {p['name']: (p['story'], p['row'])
              for p in points.Chapter(MT.M.Missions(self.game, self.folder), 5).points}
        for name in at:
            with self.subTest(name):
                d = self.same('--at', name)
                self.assertNotIn('after', d.recipe)
                self.assertEqual((d.at['story'], d.at['row']), at[name])

    def test_between_two_points(self):
        """The last point the save has passed, by its step as well as its story value."""
        _, game = self.made('--at', 'ch5-step03')
        d = self.describe(game)
        self.assertEqual(d.at['name'], 'ch5-step03')
        game.flag(16, 1, 5007)
        d = self.describe(game)
        self.assertEqual(d.at['story'], 5006)
        self.assertTrue(any('at story 5007' in x for x in d.left), d.left)

    def test_between_two_chapters(self):
        """The state after chapter 2 is at a later story value than chapter 2 ends at."""
        patch = mock.patch.dict(K.END_STORY_OVERRIDE, {self.game.chapter_end[2]: self.game.chapter_end[2] + 5})
        patch.start()
        self.addCleanup(patch.stop)
        self.assertEqual(self.same('--after', '2').state.story, self.game.chapter_end[2] + 5)
        _, game = self.made('--after', '2')
        game.flag(16, 1, self.game.chapter_end[2])
        d = self.describe(game)
        self.assertEqual(d.recipe['after'], '2')
        self.assertEqual(d.left[0], 'the save is at story %d, and the recipe stands at %d' % (d.story, d.state.story))

    def test_before_the_first_point_of_a_chapter(self):
        _, game = self.made('--after', '4')
        game.flag(16, 1, 5001)
        d = self.describe(game)
        self.assertEqual(d.recipe['after'], '4')
        self.assertTrue(any('before the first point of chapter 5' in x for x in d.left), d.left)

    def test_the_prologue(self):
        _, game = self.made('--after', '0')
        game.flag(16, 1, 6)
        d = self.describe(game)
        self.assertEqual({k: d.recipe[k] for k in d.recipe if k not in ('name', 'about')}, {'after': '0'})
        self.assertIn('prologue', d.left[0])
        with self.assertRaises(SystemExit):
            self.describe(game, '700')


class MissionTest(DescribeCase):
    def test_the_finished_ones_and_their_exits(self):
        d = self.same('--after', '6', '--missions', '700:b,720')
        self.assertIn('700:b', d.recipe['missions'])
        self.assertIn(720, d.recipe['missions'])
        self.assertIn(700, self.same('--after', '6', '--missions', '700').recipe['missions'])

    def test_one_in_progress(self):
        d = self.same('--mission', '700', '--step', 'r706', '--choices', 'b', '--objectives', '1')
        self.assertEqual([d.recipe[k] for k in ('mission', 'step', 'choices', 'objectives')],
                         ['700', 'r706', ['b'], '1'])
        d = self.same('--mission', '700')
        self.assertEqual((d.recipe['step'], 'choices' in d.recipe, 'objectives' in d.recipe), ('r701', False, False))

    def test_of_several_in_progress_the_last_one_taken(self):
        _, game = self.made('--mission', '700', '--after', '5')
        for mid, first in (720, 0), (710, 711):
            game.flag(2, MT.STATE + mid, 1)
            game.accept(mid)
            if first:
                game.flag(2, MT.STATE + first, 1)
        d = self.describe(game)                     # 720 came first, and has no step to be at
        self.assertEqual(d.recipe['mission'], '710')
        self.assertIn('mission 700 in progress at step row 701: a recipe has room for one, and --mission 700 asks for '
                      'this one', d.left)
        self.assertTrue(any(x.startswith('mission 720 in progress: ') for x in d.left), d.left)
        self.assertFalse([x for x in d.left if x.startswith('mission 710')])
        game.accept(720)                            # the last one now, but it can't be had: it is not offered again
        game.d[CT.LIST:CT.LIST + 400] = bytes(400)
        game.u32(CT.COUNT, 0)
        game.accept(700, 710, 720)
        d = self.describe(game)
        self.assertEqual(d.recipe['mission'], '710')
        self.assertIn("mission 720 in progress: the generator can't have it here: none of the steps on its way is "
                      'active', d.left)
        self.assertEqual(self.describe(game, '700').recipe['mission'], '700')
        self.assertNotIn('mission', self.describe(game, 'none').recipe)
        for bad in '720', '800':
            with self.assertRaises(SystemExit):
                self.describe(game, bad)

    def test_a_mission_or_the_point_of_a_chapter(self):
        _, game = self.made('--at', 'ch5-step03')
        for i in (700, 701):
            game.flag(2, MT.STATE + i, 1)
        game.flag(2, MT.STATE + 800, 2)
        d = self.describe(game)
        self.assertEqual((d.recipe['at'], 'mission' in d.recipe), ('ch5-step03', False))
        game.flag(16, 1, d.story + 1)               # a little past the point
        self.assertTrue(any('last point before' in x for x in self.describe(game).left))
        d = self.describe(game, '700')
        self.assertEqual((d.recipe['after'], d.recipe['mission'], 'at' in d.recipe), ('4', '700', False))
        self.assertTrue(any('the chapter in progress' in x for x in d.left), d.left)
        self.assertFalse(any('last point before' in x for x in d.left), d.left)

    def test_missions_that_share_their_state(self):
        _, game = self.made('--after', '6', '--missions', '810')
        self.assertIn(810, self.describe(game).recipe['missions'])
        self.assertNotIn(TWIN, self.describe(game).recipe['missions'])
        game.flag(2, MT.STATE + TWIN + 1, 2), game.flag(1, K.TAKEN_BASE + TWIN + 1, 1)
        self.assertIn(TWIN, self.describe(game).recipe['missions'])
        for row in 810, 815, TWIN, TWIN + 1:        # nothing taken: the finished step tells
            game.flag(1, K.TAKEN_BASE + row, 0)
        self.assertIn(TWIN, self.describe(game).recipe['missions'])
        for mid in TWIN2, 810:                      # the same states in both: only what was taken tells
            with self.subTest(mid):
                named = self.same('--after', '6', '--missions', str(mid)).recipe['missions']
                self.assertEqual([m for m in (810, TWIN, TWIN2) if m in named], [mid])
                self.assertEqual(self.same('--mission', str(mid)).recipe['mission'], str(mid))
                game = self.made('--mission', str(mid))[1]
                game.u32(CT.COUNT, 0)               # nor does the accepted list have to
                self.assertEqual(self.describe(game).under_way, [mid])

    def test_a_finished_mission_no_state_has_there(self):
        _, game = self.made('--after', '3')
        game.flag(2, MT.STATE + K.CHAPTER_ROWS[7], 2)
        d = self.describe(game)
        self.assertNotIn(K.CHAPTER_ROWS[7], d.recipe.get('missions', []))
        line = 'finished missions no state has at this point of the story: %d'
        self.assertIn(line % K.CHAPTER_ROWS[7], d.left)
        _, game = self.made('--after', '13.3')                  # finishing the game sets 720 back here
        game.flag(2, MT.STATE + 720, 2)
        self.assertIn(720, self.describe(game).recipe['missions'])
        with mock.patch.object(describe.cleared, 'missions_reset', lambda g: {720}):
            d = self.describe(game)
        self.assertNotIn(720, d.recipe.get('missions', []))
        self.assertIn(line % 720, d.left)

    def test_a_mission_left_by_its_second_exit(self):
        _, game = self.made('--after', '6')
        game.flag(2, MT.STATE + 720, 3)
        self.assertIn(720, self.describe(game).recipe['missions'])

    def test_missions_others_ask_for(self):
        """The state has them finished, whatever the save says."""
        _, game = self.made('--after', '6', '--missions', '700')
        game.flag(2, MT.STATE + 810, 0)
        d = self.describe(game)
        if 810 in d.state.done:
            self.assertIn('the state has missions finished that the save has not, as others ask for them: 810', d.left)
        self.assertEqual(810 in d.state.done, any('as others ask for them' in x for x in d.left))

    def test_the_last_one_taken_comes_first(self):
        _, game = self.made('--after', '5')
        for mid in 700, 710:
            game.flag(2, MT.STATE + mid, 1), game.flag(2, MT.STATE + mid + 1, 1)
        for order in (700, 710), (710, 700):
            game.u32(CT.COUNT, 0)
            game.accept(*order)
            self.assertEqual(self.describe(game).recipe['mission'], str(order[-1]))
        game.u32(CT.COUNT, 0)
        game.accept(700)                                        # one that is not in the list comes last
        self.assertEqual(self.describe(game).recipe['mission'], '700')
        refuse = describe.refusal
        with mock.patch.object(describe, 'refusal', lambda g, d, recipe: 'so there' if recipe['mission'] == '700' else
                               refuse(g, d, recipe)):
            d = self.describe(game)
        self.assertEqual(d.recipe['mission'], '710')
        self.assertIn("mission 700 in progress at step row 701: the generator can't have it here: so there", d.left)

    def test_a_mission_the_state_has_in_progress_by_itself(self):
        """It is not left out, and asking for it would only lead away."""
        _, game = self.made('--mission', '700')
        made = describe.build

        def opens(g, d, recipe):
            st = made(g, d, recipe)
            if 'mission' not in recipe:
                st.flags.update({(2, MT.STATE + 700): 1, (2, MT.STATE + step): 1})
            return st
        named = lambda: [x for x in self.describe(game, 'none').left if x.startswith('mission 700')]
        self.assertEqual(len(named()), 1)
        with mock.patch.object(describe, 'build', opens):
            for step, lines in (701, 0), (702, 1):
                with self.subTest(step):
                    self.assertEqual(len(named()), lines)
            _, game = self.made('--mission', '700', '--step', 'r706', '--choices', 'b')
            step = 706
            self.assertEqual(named(), [])
            game.flag(8, 12, 2)                     # kills the state has not
            self.assertEqual(len(named()), 1)

    def test_more_kills_than_a_step_asks_for(self):
        _, game = self.made('--mission', '700', '--step', 'r706', '--choices', 'b')
        game.flag(8, 12, 9)
        self.assertEqual(self.describe(game).recipe['objectives'], '2')


class CharacterTest(DescribeCase):
    def test_flight_and_a_party_of_one(self):
        d = self.same('--after', '6', '--flight')
        self.assertEqual((d.recipe['flight'], d.recipe['party']), (True, 'solo'))
        self.assertIs(self.same('--after', '6').recipe['flight'], False)

    def test_a_member_a_mission_brings(self):
        _, game = self.made('--after', '6', '--missions', '710')
        self.assertIn('Frye', self.describe(game).recipe['members'])
        game.flag(2, MT.STATE + 710, 0)
        self.assertNotIn('Frye', self.describe(game).recipe['members'])
    def test_members(self):
        self.assertEqual(self.same('--after', '5').recipe['members'], ['natural'])
        self.assertEqual(self.same('--after', '5', '--members', 'natural,Nagi').recipe['members'], ['natural', 'Nagi'])
        _, game = self.made('--after', '5')
        game.flag(1, 2007, 0)                       # Doug, whom chapter 3 brings, is not there
        members = self.describe(game).recipe['members']
        self.assertNotIn('natural', members)
        self.assertNotIn('Doug', members)
        self.assertIn('Gwin', members)

    def test_levels_hearts_classes_and_amounts(self):
        args = ['--after', '5', '--level', '33', '--funds', '1234', '--miranium', '56', '--tickets', '7', '--division',
                '3', '--party', 'Gwin,Elma', '--affinity', 'Gwin=2.5', '--class', 'cross=4,cross_rank=6,Gwin=9']
        r = self.same(*args).recipe
        self.assertEqual([r[k] for k in ('level', 'funds', 'miranium', 'tickets', 'division', 'party')],
                         ['33', 1234, 56, 7, 3, ['Gwin', 'Elma']])
        self.assertEqual(r['affinity']['Gwin'], 2.5)
        self.assertEqual(r['class'], {'cross': 4, 'cross_rank': 6, 'Gwin': 9})

    def test_a_party_slot_has_more_than_the_member(self):
        _, game = self.made('--after', '5', '--party', 'Gwin')
        game.u16(PARTY + 8 + 2, 0x1306)
        self.assertEqual(self.describe(game).recipe['party'], ['Gwin'])
        self.assertEqual(describe.from_dump(bytes(game.d), 'last').party(), [5])

    def test_a_party_the_recipe_can_not_give(self):
        _, game = self.made('--after', '5', '--party', 'Gwin,Boze', '--division', '3')
        self.assertIn('in the party without having joined, so as the game first has them: Boze',
                      self.describe(game).left)
        game.u16(PARTY + 8, 200 << 8 | 2)
        game.d[DIVISION] = 77
        d = self.describe(game)
        self.assertNotIn('division', d.recipe)
        self.assertIn('division 77, which is none of the game', d.left)
        self.assertIn('1 in the party who are no members --party knows', d.left)

    def test_numbers_past_what_a_recipe_takes(self):
        _, game = self.made('--after', '5', '--class', 'cross=1,cross_rank=3')
        game.u16(CHARACTER + RANK, 9999)
        game.u32(FUNDS, 2000000000)
        game.u16(CHARACTER + 11 * SIZE + LEVEL, 60)
        d = self.describe(game)
        self.assertEqual((d.recipe['class']['cross_rank'], d.recipe['funds']), (10, 99999999))
        left = '\n'.join(d.left)
        self.assertIn('9999 in the save, 10 in the recipe', left)
        self.assertRegex(left, 'everyone gets the level of Cross, .*Elma')

    def test_classes_beside_the_way_to_this_one(self):
        _, game = self.made('--after', '5', '--class', 'cross=2,cross_rank=3')
        self.assertFalse([x for x in self.describe(game).left if 'beside the way' in x])
        game.u16(describe.fields.CROSS_CLASSES + 2 * describe.fields.CROSS_CLASS_ROW, 4)
        self.assertTrue([x for x in self.describe(game).left if x.startswith('ranks in 1 classes')])

    def test_links(self):
        _, game = self.made('--after', '5')
        self.assertNotIn('links', self.describe(game).recipe)
        game.flag(4, LINK_FLAG, 1)
        self.assertEqual(self.describe(game).recipe['links'], [LINK])


class MapTest(DescribeCase):
    def test_probes_tyrants_and_the_collectopedia(self):
        r = self.same('--after', '5', '--gates', 'off', '--fn-sites', 'only,101=7,201', '--tyrants', '%d,%d' % (
            WT.STRONG, WT.OTHER), '--collectopedia', '2,5').recipe
        self.assertEqual((r['fn_sites'], r['gates']), (['only', '101=7', '201'], 'off'))
        self.assertEqual(r['tyrants'], [WT.STRONG, WT.OTHER])
        self.assertEqual(r['collectopedia'], [2, 5])

    def test_a_site_without_a_probe_stays_without(self):
        """`only` keeps the probes off that the tyrant beside a site would bring."""
        d = self.same('--after', '5', '--gates', 'off', '--fn-sites', 'only,101')
        self.assertEqual(d.recipe['fn_sites'], ['only', '101'])
        _, game = self.made('--after', '5', '--gates', 'off', '--fn-sites', 'only')
        game.flag(2, CLEAR + 20, 3)
        d = self.describe(game)
        self.assertEqual(d.recipe['tyrants'], [WT.OTHER])
        self.assertTrue(any('enemy rows %d' % WT.OTHER in x for x in d.left), d.left)

    def test_survey_rewards_the_save_has_not_claimed(self):
        _, game = self.made('--after', '5', '--gates', 'off', '--fn-sites', 'only,101=7,201')
        rewards = lambda: [x for x in self.describe(game).left if 'survey rewards' in x]
        self.assertEqual(rewards(), [])
        for at in self.describe(game).reward_bytes():
            game.d[at] = 0
        self.assertRegex(rewards()[0], '^survey rewards claimed in the state, and not in the save: [1-9]$')

    def test_places_and_boxes_are_counted(self):
        _, game = self.made('--after', '5', '--gates', 'off', '--fn-sites', 'only')
        before = [x for x in self.describe(game).left if 'treasure boxes' in x]
        self.assertFalse(before)
        game.flag(1, K.BOX_OPENED + WT.EASY_BOX, 1)
        left = self.describe(game).left
        self.assertTrue(any(re.match('1 of the 1 treasure boxes opened', x) for x in left), left)


class ThingsTest(DescribeCase):
    def test_items(self):
        _, game = self.made('--after', '5')
        for typ, i, n in (26, 5, 7), (26, 6, 255), (26, 4000, 2), (25, 3, 1), (31, 77, 4), (28, 2, 5), (29, 5, 1), (
                27, 4, 12), (30, 9, 2):
            game.stack(typ, i, n)
        d = self.describe(game)
        r = d.recipe
        self.assertEqual(r['items'], ['precious:3', 'material:5x7', 'material:6x99', 'collectible:4x12', 'battle:77x4'])
        self.assertEqual((r['probes'], r['key_items']), (['2x5'], ['5']))
        left = '\n'.join(d.left)
        for text in ('1 stacks past the 99', "1 kinds of item the game's tables do not have", '2 items of type 30'):
            self.assertIn(text, left)

    def test_what_the_state_gives_is_not_asked_twice(self):
        """Made again from the recipe, the save has each item as often as before."""
        _, game = self.made('--after', '5', '--skells', 'license', '--items', 'material:5x3', '--gear',
                            'cross:armor:40,bag:armor:41,Elma:weapon:18')
        d = self.describe(game)
        again = CT.FakeGame().load('\n'.join(d.state.lines()), '\n'.join(d.state.grants))
        count, worn = describe.readback.items, describe.readback.worn
        self.assertEqual(count(again.d), count(game.d))
        at = lambda g: {k: v[:2] for k, v in worn(g.d).items()}
        self.assertEqual(at(again), at(game))

    def test_gear(self):
        _, game = self.made('--after', '5')
        for typ, i, who in (2, 40, 0), (6, 18, 11), (2, 41, None), (10, 7, None), (18, 8, None), (19, 8, None):
            game.piece(typ, i)
            if who is not None:
                game.equip(who, typ, i)
        game.piece(4, 43)
        game.u32(0x696C0, 5 | 21 << 13 | 1 << 19)           # an augment
        d = self.describe(game)
        for text in ('cross:armor:40', 'Elma:weapon:18', 'bag:armor:41', 'bag:armor:43', 'bag:skell-armor:7',
                     'bag:skell-weapon:8'):
            self.assertEqual(d.recipe['gear'].count(text), 1, d.recipe['gear'])
        left = '\n'.join(d.left)
        self.assertIn('1 augments', left)
        self.assertIn('1 pieces of gear with no kind', left)

    def test_a_piece_under_a_suit_is_left_out(self):
        _, game = self.made('--after', '5')
        for typ, i in (2, 42), (4, 43):
            game.piece(typ, i)
            game.equip(0, typ, i)
        d = self.describe(game)
        self.assertIn('cross:armor:42', d.recipe['gear'])
        self.assertNotIn('cross:armor:43', d.recipe['gear'])
        self.assertIn('bag:armor:43', d.recipe['gear'])
        self.assertIn('1 pieces worn', '\n'.join(d.left))

    def test_skells(self):
        _, game = self.made('--after', '6', '--missions', str(K.LICENSE_MISSION))
        at = [0xC35C + 0x400 * n for n in range(60)]
        have = sum(bool(game.d[o + 0xC]) for o in at)
        self.assertEqual(have, 1)
        game.skell(7, 812.5), game.skell(7, 812.5), game.skell(99, 1)
        d = self.describe(game)
        self.assertEqual((d.recipe['skells'], d.recipe['fuel']), ([51] * 3, '812'))
        self.assertIn('1 Skells of frames without a preset', d.left)
        for fuel, want in (float('nan'), 0), (float('inf'), 0), (-5, 0), (3e9, None):
            game = self.made('--after', '6', '--missions', str(K.LICENSE_MISSION))[1]
            struct.pack_into('<f', game.d, 0xC35C + 0x3FC, fuel)
            d = self.describe(game)
            line = [x for x in d.state.grants if x.startswith('fuel')]
            self.assertEqual(line, ['fuel %s' % d.recipe['fuel']])      # the tank's size where that is less
            self.assertEqual(any('holds no more' in x for x in d.left), want is None)
            if want is not None:
                self.assertEqual(d.recipe['fuel'], str(want))
        game.d[0xC35C:0xC35C + 0x400] = bytes(0x400)
        self.assertIn('the state has a Skell, which comes with the Skell License', self.describe(game).left)
        game = self.made('--after', '5')[1]
        game.skell()
        d = self.describe(game)
        self.assertNotIn('skells', d.recipe)
        self.assertIn('without the Skell License', '\n'.join(d.left))

    def test_items_of_type_65(self):
        """They are in no list of the save: a byte each, and a new game has 103."""
        _, game = self.made('--after', '5')
        at = describe.readback.TYPE65
        about = lambda: [x for x in self.describe(game).left if 'type 65' in x or 'has more of' in x]
        self.assertEqual(about(), [])
        game.d[at + 1:at + 104] = b'\1' * 103
        self.assertEqual(about(), [])
        game.d[at + 104:at + 107] = b'\1' * 3
        self.assertEqual(about(), ['3 items of type 65'])
        wrapped = savegen.make_state

        def gives(*args):
            st = wrapped(*args)
            st.grants += ['item 65 104 1', 'item 65 200 1']
            return st
        with mock.patch.object(savegen, 'make_state', gives):
            self.assertEqual(about(), ['2 items of type 65', '1 kinds of item the state has more of than the save'])

    def test_too_many_grants_and_no_gear_in_the_box(self):
        """What is worn is not cut in its place."""
        for args in ('--gear', 'cross:armor:40'), ():
            _, game = self.made('--after', '5', *args)
            self.assertEqual('gear' in self.describe(game).recipe, bool(args))
            grants = len(self.describe(game).state.grants)
            with self.subTest(args), mock.patch.object(savegen, 'DEV_GRANT_MAX', grants - 1), \
                    contextlib.redirect_stderr(io.StringIO()) as err:
                with self.assertRaises(SystemExit):
                    d = bytes(game.d)
                    describe.Description(self.game, self.folder, describe.from_dump(d, 'last'), d)
                self.assertIn('%d grants, and the game takes' % grants, err.getvalue())

    def test_more_settings_than_a_state_takes(self):
        _, game = self.made('--after', '5', '--collectopedia', 'all')
        game.flag(4, LINK_FLAG, 1)
        whole = self.describe(game)
        self.assertIn('collectopedia', whole.recipe)
        with mock.patch.object(savegen, 'DEV_STATE_MAX', len(whole.state.lines()) - 2):
            d = self.describe(game)
        self.assertEqual(('links' in d.recipe, 'collectopedia' in d.recipe), (False, True))
        self.assertTrue(any(x.startswith('the 1 Affinity Chart links: ') for x in d.left), d.left)
        with mock.patch.object(savegen, 'DEV_STATE_MAX', len(whole.state.lines()) - 3):
            d = self.describe(game)
        self.assertNotIn('collectopedia', d.recipe)
        with mock.patch.object(savegen, 'DEV_STATE_MAX', 50), self.assertRaises(SystemExit):
            self.describe(game)

    def test_what_the_state_brings_is_not_named_again(self):
        _, game = self.made('--after', '5')
        game.stack(26, 5, 7), game.stack(26, 6, 2)
        self.assertEqual(self.describe(game).recipe['items'], ['material:5x7', 'material:6x2'])
        make = savegen.make_state

        def gives(*args):
            st = make(*args)
            st.grants += ['item 26 5 3', 'item 26 6 4']
            return st
        with mock.patch.object(savegen, 'make_state', gives):
            d = self.describe(game)
        self.assertEqual(d.recipe['items'], ['material:5x4'])
        self.assertIn('1 kinds of item the state has more of than the save', d.left)

    def test_cross_has_the_last_skell(self):
        """`--skells` puts Cross into the last one."""
        _, game = self.made('--after', '6', '--missions', str(K.LICENSE_MISSION))
        game.d[0xC35C:0xC35C + 0x400] = bytes(0x400)
        for frame, owner in (7, 0), (9, 5):
            game.d[game.skell(frame, 3000) + describe.SKELL_OWNER] = owner
        d = self.describe(game)
        self.assertEqual((d.recipe['skells'], d.recipe['fuel']), ([52, 51], '1000'))
        self.assertTrue(any('fuel, 1000: the smallest tank' in x for x in d.left), d.left)

    def test_parts_a_skell_brings(self):
        """The game puts a copy of each part of a preset into the item box: the recipe doesn't ask for those again."""
        _, game = self.made('--after', '6', '--missions', str(K.LICENSE_MISSION))
        game.d[0xC35C:0xC35C + 0x400] = bytes(0x400)
        game.skell(9, 1000)
        bag = lambda: [x for x in self.describe(game).recipe.get('gear', []) if 'skell' in x]
        self.assertIn('3 kinds of item the state has more of than the save', self.describe(game).left)    # sold
        armor = describe.Grants(self.game.t, {}).gear_type('skell-armor', 7)
        game.piece(armor, 7), game.piece(18, 8), game.piece(18, 8), game.piece(16, 6)
        self.assertEqual(bag(), [])
        self.assertFalse([x for x in self.describe(game).left if 'with no kind' in x or 'has more of' in x])
        game.piece(armor, 7), game.piece(18, 8)
        self.assertEqual(bag(), ['bag:skell-armor:7', 'bag:skell-weapon:8'])

    def test_numbers(self):
        self.assertEqual(describe.numbers([1, 2, 3, 4]), '1, 2, 3, 4')
        self.assertEqual(describe.numbers([*range(23)]), ', '.join(map(str, range(20))) + ' and 3 more')

    def test_more_gear_than_a_state_takes(self):
        _, game = self.made('--after', '5')
        game.piece(2, 40), game.equip(0, 2, 40)
        for _ in range(40):
            game.piece(2, 41)
        whole = self.describe(game)
        keep = savegen.DEV_GRANT_MAX
        self.addCleanup(setattr, savegen, 'DEV_GRANT_MAX', keep)
        savegen.DEV_GRANT_MAX = len(whole.state.grants) - 5
        d = self.describe(game)
        self.assertEqual(len(d.state.grants), savegen.DEV_GRANT_MAX)
        self.assertIn('cross:armor:40', d.recipe['gear'])
        self.assertIn('5 pieces of gear in the item box', '\n'.join(d.left))
        savegen.DEV_GRANT_MAX = len(whole.state.grants) - 41    # not even without all of them: what is worn stays
        with self.assertRaises(SystemExit), contextlib.redirect_stderr(io.StringIO()) as err:
            describe.Description(self.game, self.folder, describe.from_dump(bytes(game.d), 'last'), bytes(game.d))
        self.assertIn('grants, and the game takes', err.getvalue())


class LogTest(DescribeCase):
    ARGS = ('--after', '5', '--gates', 'off', '--fn-sites', 'only,101=7,201', '--level', '20', '--party', 'Elma,Gwin',
            '--funds', '900', '--missions', '700:b')

    def test_a_log_gives_what_a_dump_does(self):
        _, game = self.made(*self.ARGS)
        want = {k: v for k, v in self.describe(game).recipe.items() if k not in ('about', 'gear', 'items', 'key_items')}
        code, recipe, out, err = self.command(self.file('xcx.log', ['hello', *log_lines(game.d)]))
        self.assertEqual(code, 0, err)
        want['fn_sites'] = ['only', '101', '201']               # which probe is at 101, a log does not say
        del recipe['about']
        self.assertEqual(recipe, want)
        self.assertIn('which probe is at the 2 FrontierNav sites', out)
        self.assertIn('save: story 5025, made on map ma0101 at 10,20,30, at 12:34\n', out)

    def test_what_a_log_says_of_its_snapshot(self):
        """Our own words, never the rest of the line; and a map's name is letters and digits."""
        _, game = self.made(*self.ARGS)
        report = self.dir / 'r.json'
        for live, shown in (b'ma0101', 'ma0101'), (b'\xff/../a', '?'):
            lines = log_lines(game.d, live=live)
            lines.append('[host] state-store: not written (1) C:/Users/%s/x' % NAME)
            code, _, out, err = self.command(self.file('xcx.log', lines), '--report', str(report))
            self.assertEqual(code, 0, err)
            self.assertIn('note: a later snapshot was not written', out)
            self.assertIn('on map %s at' % shown, out)
            self.assertNotIn(NAME, out + report.read_text())

    def test_the_moment(self):
        _, game = self.made(*self.ARGS)
        lines = log_lines(game.d, 5.0, 'load', (9.0, 16, 1, 5025, 5030), (12.0, 16, 1, 5030, 6001))
        path = self.file('xcx.log', lines)
        stories = [self.command(path, '--report', str(self.dir / 'r.json'), '--when', w)[0] or
                   json.loads((self.dir / 'r.json').read_text())['story'] for w in ('t=5', 't=10', 'last')]
        self.assertEqual(stories, [5025, 5030, 6001])
        self.assertIn('--when', self.refused(path, '--when', 'noon'))
        self.assertIn('before t=1', self.refused(path, '--when', 't=1'))

    def test_the_moment_of_a_crash(self):
        """The log up to its FATAL line; of a report, crash.txt first."""
        _, game = self.made(*self.ARGS)
        change = '[host] state-change: t=%.1f 16:1 %d>%d'
        lines = [*log_lines(game.d), change % (9, 5025, 5030), '[host] FATAL: x', change % (12, 5030, 6001)]
        report = self.dir / 'r.json'

        def story(path, when):
            self.assertEqual(self.command(path, '--report', str(report), '--when', when)[0], 0)
            return json.loads(report.read_text())['story']
        log = self.file('xcx.log', lines)
        self.assertEqual((story(log, 'crash'), story(log, 'last')), (5030, 6001))
        path = self.dir / 'both.zip'
        with zipfile.ZipFile(path, 'w') as z:
            z.writestr('logs/xcx.log', '\n'.join(lines[:-2]))
            z.writestr('crash.txt', '\n'.join(['Game state (state_log)', *log_lines(game.d)]))
        self.assertEqual((story(path, 'crash'), story(path, 'last')), (5025, 5030))

    def test_a_report_zip_and_a_crash(self):
        _, game = self.made(*self.ARGS)
        path = self.dir / 'report.zip'
        with zipfile.ZipFile(path, 'w') as z:
            z.writestr('logs/xcx.log', 'nothing here')
            z.writestr('crash.txt', '\n'.join(['Game state (state_log)', *log_lines(game.d)]))
        self.assertEqual(self.command(path)[1]['after'], '5')
        self.assertEqual(self.command(self.file('crash.txt', ['Game state (state_log)', *log_lines(game.d)]))[0], 0)

    def test_files_it_can_not_read(self):
        _, game = self.made(*self.ARGS)
        lines = log_lines(game.d)
        with zipfile.ZipFile(self.dir / 'other.zip', 'w') as z:
            z.writestr('readme.txt', 'x' * 5000)
        whole = (self.dir / 'other.zip').read_bytes()
        with zipfile.ZipFile(self.dir / 'flip.zip', 'w', zipfile.ZIP_DEFLATED) as z:
            z.writestr('logs/xcx.log', '\n'.join(lines))
        flip = bytearray((self.dir / 'flip.zip').read_bytes())
        flip[60:80] = bytes(20)
        with zipfile.ZipFile(self.dir / 'stored.zip', 'w') as z:
            z.writestr('logs/xcx.log', 'C:/%s/x' % NAME * 9)
        quoting = bytearray((self.dir / 'stored.zip').read_bytes())
        quoting[26] += 30                           # a name that runs on into the log
        unnamed = (self.dir / 'stored.zip').read_bytes().replace(b'logs/', b'l\xffgs/')
        at = unnamed.rindex(b'PK\1\2') + 8
        unnamed = unnamed[:at] + struct.pack('<H', 0x800) + unnamed[at + 2:]    # said to be UTF-8, and is not
        past = CT.FakeGame().load('scenario=60000')
        past.u16(CHARACTER + LEVEL, 5)
        for name, data, why in (
                ('a.bin', game.d[:-1], 'not a whole game data dump'), ('b.bin', bytes(len(game.d)), 'no save'),
                ('c.log', ['hello'], 'no readable state-store snapshot'), ('d.log', b'', 'no readable'),
                ('e.log', [lines[0][:300]], 'no readable'), ('f.log', lines[:-1], 'no readable'),
                ('g.log', ['[host] state_log: off on game 1.0.1 (2.0.0 only)'], 'game version 1.0.1'),
                ('h.log', [x.replace(': v1', ': v9') for x in lines], 'in a layout that'),
                ('q.log', ['[host] state_log: off on game C:/%s (2.0.0 only)' % NAME], 'another game version'),
                ('r.zip', quoting, 'the zip is damaged'), ('s.zip', unnamed, 'the zip is damaged'),
                ('i.zip', whole, 'neither logs/xcx.log nor crash.txt'), ('j.zip', whole[:-30], 'cut short'),
                ('n.zip', flip, 'cannot read'), ('o.log', log_lines(game.d, clock=float('nan')), 'damaged'),
                ('p.log', [*lines, '[host] state-change: t=5.0.1 1:5 0>1'], 'damaged'),
                ('k.bin', past.d, 'past the end'), ('l.log', log_lines(bytes(len(game.d))), 'no save')):
            with self.subTest(name):
                said = self.refused(self.file(name, data))
                self.assertIn(why, said)
                self.assertNotIn(NAME, said)
        self.assertIn('cannot read', self.refused(self.dir / 'missing.log'))
        with mock.patch.object(describe.state_log, 'FILE_MAX', 10):
            self.assertIn('larger than any the game writes', self.refused(self.dir / 'flip.zip'))
        many = self.file('w.log', log_lines(game.d, 5.0, 'load', (6.0, 1, 5, 0, 1), (7.0, 1, 5, 1, 0)))
        with mock.patch.object(describe.state_log, 'CHANGES_MAX', 1):
            self.assertIn('larger than any the game writes', self.refused(many))
        with mock.patch.object(describe.state_log, 'read_inputs', side_effect=Exception(NAME)):
            said = self.refused(many)
        self.assertIn('cannot read', said)
        self.assertNotIn(NAME, said)
        long = self.file('v.log', ['[host] state_log: off on game 1.%s (2.0.0 only)' % ('9' * 1000)])
        self.assertIn('another game version', self.refused(long))
        self.assertIn('a dump is of one moment', self.refused(self.file('m.bin', game.d), '--when', 't=3'))


class CommandTest(DescribeCase):
    def test_a_file_that_cannot_be_written(self):
        _, game = self.made('--after', '5')
        path = self.file('gamedata.bin', game.d)
        for option in '--out', '--report':
            with self.subTest(option), mock.patch.object(savegen, 'write_out', side_effect=OSError(28, 'disk full')):
                said = self.refused(path, option, str(self.dir / 'x.json'))
                self.assertIn('the file of %s, which can be incomplete now: disk full' % option, said)

    def test_the_written_recipe_makes_the_described_state(self):
        _, game = self.made('--mission', '700', '--after', '5', '--gear', 'cross:armor:40', '--party', 'Elma')
        path = self.file('gamedata.bin', game.d)
        code, recipe, out, err = self.command(path, '--name', 'kettle')
        self.assertEqual((code, recipe['name']), (0, 'kettle'), err)
        self.assertIn('mission 700 in progress at step row 701', out)
        self.assertTrue(out.startswith("the state gives 100% of the save's flag values ("), out)
        made = self.dir / 'made.txt'
        with contextlib.redirect_stderr(io.StringIO()):
            savegen.main(['--game', self.folder, 'state', '--recipe', str(self.dir / 'recipe.json'), '--out',
                          str(made)])
        want = self.describe(game).state
        strip = lambda text: [x for x in text.splitlines() if not x.startswith('#')]
        self.assertEqual(strip(made.read_text()), strip('\n'.join(want.lines())))
        self.assertEqual(strip(Path(str(made) + '.grant.txt').read_text()), strip('\n'.join(want.grants)))

    def test_the_fields_a_log_has_otherwise(self):
        _, game = self.made('--after', '5', '--party', 'solo', '--gates', 'off', '--fn-sites', 'only,101=7')
        game.u16(CHARACTER + 2 * SIZE + LEVEL, 60)
        report = self.dir / 'r.json'
        self.assertEqual(self.command(self.file('xcx.log', log_lines(game.d)), '--report', str(report))[0], 0)
        said = json.loads(report.read_text())['different']
        self.assertEqual(said['data:%x:u16' % (CHARACTER + 2 * SIZE + LEVEL)]['save'], 60)
        self.assertFalse([x for x in said if x.startswith('data:%x' % (K.FN_SITES >> 8))])     # not in a log
        lines = log_lines(game.d, spot=float('nan'))
        code, _, out, err = self.command(self.file('nan.log', lines), '--report', str(report))
        self.assertEqual((code, json.loads(report.read_text())['live']), (0, {}), err)
        self.assertNotIn('nan', out)

    def test_every_difference_by_id_and_value(self):
        _, game = self.made('--after', '5', '--party', 'solo')
        seen = next(i for i in range(K.SCENE_SEEN, K.SCENE_SEEN + 9000) if game.get(
            CT.STORE + CT.WIDTHS[1] + i // 32 * 4) >> i % 32 & 1)
        game.flag(1, seen, 0), game.flag(32, 900, 5)
        game.u16(CHARACTER + 2 * SIZE + LEVEL, 60)
        struct.pack_into('<3f', game.d, describe.STANDS, 1.5, -2, 30)
        game.u32(describe.TIME, 3 << 17 | 21 << 12 | 7 << 6)
        report = self.dir / 'r.json'
        code, _, out, err = self.command(self.file('gamedata.bin', game.d), '--report', str(report))
        self.assertEqual(code, 0, err)
        said = json.loads(report.read_text())
        self.assertIn('everyone gets the level of Cross', '\n'.join(said['left_out']))
        self.assertFalse([x for x in said['different'].values() if x['save'] == x['state']])
        self.assertEqual(said['only_in_save'], {'flag:32:900': 5})
        level = 'data:%x:u16' % (CHARACTER + 2 * SIZE + LEVEL)
        self.assertEqual({k: said['different'][k] for k in ('flag:1:%d' % seen, level)},
                         {'flag:1:%d' % seen: {'save': 0, 'state': 1},
                          level: {'save': 60, 'state': int(self.describe(game).recipe['level'])}})
        self.assertIn('the state has otherwise: flag:1:%d 1, not 0, ' % seen, out)
        self.assertIn('made at 1.5,-2,30, at 21:07\n', out)

    def test_printed_without_out(self):
        _, game = self.made('--after', '5')
        out, err = io.StringIO(), io.StringIO()
        with contextlib.redirect_stdout(out), contextlib.redirect_stderr(err):
            describe.main(['--game', self.folder, str(self.file('gamedata.bin', game.d))])
        self.assertEqual(json.loads(out.getvalue())['after'], '5')
        self.assertIn('story 5025', err.getvalue())

    def test_nothing_says_whose_save_it_was(self):
        """The player's name is in the save, in the log and in the path of both."""
        _, game = self.made('--after', '6', '--missions', str(K.LICENSE_MISSION))
        name = NAME.encode()
        game.d[0xC35C + 0xC:0xC35C + 0xC + len(name)] = name
        for at in (CHARACTER, CHARACTER + 0x10, CHARACTER + 0x30):
            game.d[at:at + len(name)] = name
        log = [r'[host] game folder C:\Users\%s\game' % NAME, *log_lines(game.d), '[host] hello %s' % NAME]
        for path in self.file('%s.bin' % NAME, game.d), self.file('%s.log' % NAME, log):
            report = self.dir / 'r.json'
            code, recipe, out, err = self.command(path, '--report', str(report))
            self.assertEqual(code, 0, err)
            for text in json.dumps(recipe), out, err, report.read_text():
                self.assertNotIn(NAME.lower(), text.lower())

    def test_where_it_writes(self):
        _, game = self.made('--after', '5')
        path = self.file('gamedata.bin', game.d)
        self.assertIn('not a file in a folder', self.refused(path, '--report', str(self.dir / 'none' / 'r.json')))
        before = path.read_bytes()
        self.assertIn('different files', self.refused(path, '--report', str(path)))
        self.assertEqual(path.read_bytes(), before)
        romfs = Path(self.folder) / 'romfs' / 'romfs.bin'
        before = romfs.read_bytes() if romfs.exists() else None
        self.assertIn('different files', self.refused(path, '--report', str(romfs)))
        self.assertEqual(romfs.read_bytes() if romfs.exists() else None, before)


if __name__ == '__main__':
    unittest.main()
