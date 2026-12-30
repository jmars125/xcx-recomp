"""Talks played, people met and the Affinity Chart (tools/savegen/relations.py) on made-up scripts and
tables: no game, no game data.

The rules are tested on missions 500 (step 501 with two exits, then 502 or 503), 600 (needs 500) and 700 (from story
4000, one step), with events given as script_events() makes them. The state tests run the command line on the chapter 5
of savegen_learn_test.py, with talks of their own.
"""
import json
import sys
import unittest
import unittest.mock
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(HERE.parent / 'tools' / 'savegen'))
import savegen_fixture as F  # noqa: E402
import savegen_learn_test as LT  # noqa: E402
import savegen_missions_test as MT  # noqa: E402
import sb_fixture  # noqa: E402
import gameconst as K  # noqa: E402
import relations as R  # noqa: E402
import rules  # noqa: E402
import savegen  # noqa: E402

LOCAL = sb_fixture.LOCAL


def sets(name, row, value):
    return 'evt_status.set', value, row, name


def check(*parts, any=0):
    return [('evt_cond.begin', any), *(('evt_cond.state', v, i, kind) for kind, i, v in parts), ('evt_cond.exec',),
            ('evt_cond.result',)]


def events_of(**functions):
    return R.script_events(sb_fixture.program(functions, locals={'event1': [1], 'event2': [1]}))


# ---- reading scripts --------------------------------------------------------------------------------------------

class ScriptTest(unittest.TestCase):
    def ways(self, body, **more):
        return R.Script(sb_fixture.program({'f': body}, **more)).paths('f')

    def test_every_answer_is_a_way(self):
        got = self.ways([('answer', {1: [('return', 5)], 2: [('return', 6)]}), ('return', 7)])
        self.assertEqual(sorted(ret for _, _, ret in got), [5, 6, 7])

    def test_what_is_known_takes_one_way(self):
        for start, back in ((3, 10), (0, 20)):      # 0: written without a table of its own
            got = self.ways([('if', [('push', LOCAL)], [('return', 10)]), ('return', 20)], locals={'f': [start]})
            self.assertEqual([ret for _, _, ret in got], [back])

    def test_a_local_can_be_set(self):
        body = [('set', 1, 8), ('return', LOCAL + 1)]
        self.assertEqual(self.ways(body, locals={'f': [1, 2]})[0][2], 8)
        self.assertEqual(self.ways(body[1:], locals={'f': [1, 2]})[0][2], 2)

    def test_a_switch_on_a_known_value(self):
        for start, back in ((1, 5), (2, 6), (3, 7)):
            got = self.ways([('answer', {1: [('return', 5)], 2: [('return', 6)]}, LOCAL), ('return', 7)],
                            locals={'f': [start]})
            self.assertEqual([ret for _, _, ret in got], [back])
        self.assertEqual([ret for _, _, ret in self.ways([('answer', {}), ('return', 7)])], [7])

    def test_a_loop_ends(self):
        got = self.ways([('while', [('m.result',)], [('m.x',)]), ('return', 1)])
        self.assertEqual(sorted((sum(n == 'm.x' for n, _ in calls), ret) for calls, _, ret in got),
                         [(0, 1), (1, 1), (2, 1)])
        self.assertEqual(self.ways([('while', [('push', True)], [('m.x',)]), ('return', 1)]), [])

    def test_what_no_script_of_the_game_has(self):
        ask = ('if', [('m.result',)], [('m.x',)])
        self.assertEqual(len(self.ways([ask] * 11)), 2048)
        for said, body in (('more than 4000 ways through f', [ask] * 12),
                           ('f goes back on a check', [('until', [('m.result',)])]),
                           ('a call in f without', [('m.x',), ('push', 'x'), ('op', 'PLUGIN', 0)]),
                           ('a call in f without', [('m.x',), ('push', 9), ('op', 'PLUGIN', 0)]),
                           ('NOT in f', [('push', 1), ('op', 'NOT')])):
            with self.assertRaisesRegex(ValueError, said):
                self.ways(body)
        with self.assertRaisesRegex(ValueError, 'f goes back on a check'):
            self.ways([('m.result',), ('op', 'JPF_SELF')])
        self.assertEqual(self.ways([('until', [('push', 0)])]), [])         # it goes round for ever
        self.assertEqual(self.ways([('op', 'JMP_SELF')]), [])
        with unittest.mock.patch.object(R, 'MAX_PATHS', 2048):
            self.assertEqual(len(self.ways([ask] * 11)), 2048)
        self.assertEqual(len(self.ways([('until', [('push', 1)])])), 1)

    def test_a_switch_that_goes_back_and_code_that_runs_on(self):
        for k, new, said in ((0, b'\xff\xff\xff\xfe', 'f goes back on a choice'),
                             (8, b'\xff\xff\xff\xfe', 'f goes back on a choice'), (8, b'\0\0\0\0', 'back on a choice'),
                             (0, b'\0\0\1\0', 'f goes on outside its code')):
            data = sb_fixture.program({'f': [('answer', {1: [('return', 5)]}, LOCAL + 0)]}, locals={'f': [3]})
            at = data.index(b'\0\0\0\x01', data.index(bytes([sb_fixture.OPS.index('SWITCH'), 1]))) - 4 + k
            data = data[:at] + new + data[at + 4:]
            with self.assertRaisesRegex(ValueError, said):
                R.Script(data).paths('f')

    def test_more_values_than_locals(self):
        data = sb_fixture.program({'f': [('return', LOCAL)]}, locals={'f': [77]})
        at = data.index((8).to_bytes(4, 'little') + (1).to_bytes(4, 'little') + (3).to_bytes(4, 'little')) + 4
        with self.assertRaisesRegex(ValueError, '1 locals and values for 2130706433'):
            R.Script(data[:at + 3] + b'\x7f' + data[at + 4:])
        with self.assertRaisesRegex(ValueError, '1 locals and values for 0'):
            R.Script(data[:at] + b'\0' + data[at + 1:])

    def test_an_equality_a_fraction_and_nothing(self):
        for body in ([('op', 'LD_NIL')], [('op', 'POOL_FIXED', 0)],
                     *([('push', 1, 1), ('op', x)] for x in ('EQ', 'LT', 'LE', 'ADD', 'SUB'))):
            got = self.ways([('push', 9), ('if', body, [('m.x',)]), ('op', 'RET')])
            self.assertEqual(sorted((len(calls), ret) for calls, _, ret in got), [(0, 9), (1, 9)])

    def test_numbers(self):
        for n in (0, 4, 100, 200, 300, -3, -300):
            self.assertEqual(self.ways([('return', n)])[0][2], n)

    def test_the_calls_and_their_arguments(self):
        (calls, _, _), = R.Script(sb_fixture.program({'f': [('a.b', 7, 'x'), ('call', 'g', 9)], 'g': []})).paths('f')
        self.assertEqual(calls, [('a.b', [7, 'x']), ('', [9])])


class EventsTest(unittest.TestCase):
    def test_triggers_pages_and_writes(self):
        got = events_of(
            checkEventID=[('if', check(('QUEST', 501, 1)), [('return', 1)]), ('return', 2)],
            event1=[('return', 0)],
            event1_1_exec=[sets('RELATE', 7, 3), ('answer', {
                1: [sets('RELATE', 7, 4), sets('QUEST_COMP1', 501, 0), ('return', 0)], 2: [('return', 2)]}),
                ('return', 0)],
            event1_2_exec=[sets('RELATE_HIDE', 7, 6), sets('QUEST_COMP3', 501, 0), ('return', 0)],
            event2=[('return', 0)], event2_1_exec=[sets('RELATE_TO', 8, 2), ('evt_quest.play', 600), ('return', 0)])
        asks = lambda holds: [[['if', False, [['QUEST', 501, 1]], holds]]]
        self.assertEqual([(n, t) for n, t, _ in got], [(1, asks(True)), (2, asks(False))])
        self.assertEqual(got[0][2], [
            [['RELATE', 7, 3], ['RELATE', 7, 4], ['QUEST_COMP1', 501, 0]],
            [['RELATE', 7, 3], ['RELATE_HIDE', 7, 6], ['QUEST_COMP3', 501, 0]], [['RELATE', 7, 3]]])
        self.assertEqual(got[1][2], [[['RELATE_TO', 8, 2], ['PLAY', 600, 0]]])

    def test_pages_that_lead_back_end(self):
        got = events_of(event1=[], event1_1_exec=[sets('RELATE', 7, 3), ('return', 2)],
                        event1_2_exec=[sets('RELATE', 7, 4), ('return', 1)])
        self.assertEqual(got, [(1, [[]], [[['RELATE', 7, 3], ['RELATE', 7, 4]]])])

    def test_a_check_with_nothing_in_it_always_holds(self):
        got = events_of(event1=[], event1_1_exec=[('if', check(), [sets('RELATE', 7, 1), ('return', 0)]),
                                                  sets('RELATE', 7, 5), ('return', 0)])
        self.assertEqual(got, [(1, [[]], [[['RELATE', 7, 1]]])])

        got = events_of(checkEventID=[('if', check(), [('return', 1)]), ('return', 1)],
                        event1=[], event1_1_exec=[sets('RELATE', 7, 1), ('return', 0)])
        self.assertEqual([t for _, t, _ in got], [[[]]])

    def test_order_and_any_or_all(self):
        both = [['QUEST', 501, 2], ['QUEST', 501, 3]]
        for some in (0, 1):
            (_, _, paths), = events_of(event1=[], event1_1_exec=[
                sets('QUEST_COMP1', 501, 0), ('if', check(*both, any=some), [sets('RELATE', 7, 1)]), ('return', 0)])
            done = ['QUEST_COMP1', 501, 0]
            self.assertEqual(sorted(paths, key=len), [[done, ['if', bool(some), both, False]],
                                                      [done, ['if', bool(some), both, True], ['RELATE', 7, 1]]])

    def test_events_that_write_no_link(self):
        got = events_of(event1=[], event1_1_exec=[sets('MONEY', 3, 1), ('evt_quest.play', 600), ('return', 0)],
                        event2=[], event2_1_exec=[('return', 0)])
        self.assertEqual(got, [(1, [[]], [[['PLAY', 600, 0]]]), (2, [[]], [[]])])

    def test_settings_no_script_of_the_game_has(self):
        for body in ([sets('RELATE', 7, 16)], [sets('RELATE', 7, -1)], [sets('RELATE', 7, 'x')],
                     [sets('NPC_NAME', 7, 2)], [sets('NPC_FACE', 7, 2)], [sets('NPC_JOB', 7, 256)],
                     [sets('NPC_CHARA', 'x', 1)], [sets('RELATE', 'x', 1)], [('evt_status.set', 7, 'RELATE')],
                     [('evt_status.set', 7, 'QUEST_COMP1')],
                     [('evt_quest.play', 'x')], [('evt_quest.play',)], [('return', 'x')],
                     [('if', check(('QUEST', 'x', 1)), [])], [('if', check((5, 501, 1)), [])]):
            with self.assertRaises(ValueError):
                events_of(event1=[], event1_1_exec=[*body, ('return', 0)])
        self.assertEqual(events_of(event1=[], event1_1_exec=[sets('RELATE', 7, 15), ('evt_status.set',),
                                                             ('return', 0)]), [(1, [[]], [[['RELATE', 7, 15]]])])
        many = {'event1_%d_exec' % k: [('answer', {n: [sets('RELATE', k * 10 + n, 1), ('return', k + 1)]
                                                   for n in range(9)}), ('return', k + 1)] for k in range(1, 5)}
        with self.assertRaisesRegex(ValueError, 'more than 4000 ways through event1'):
            events_of(event1=[], **many, event1_5_exec=[('return', 0)])
        with unittest.mock.patch.object(R, 'MAX_PAGES', 3), self.assertRaisesRegex(ValueError, 'through event1'):
            events_of(event1=[], **{'event1_%d_exec' % k: [('return', k + 1)] for k in range(1, 5)})

    def test_every_event_and_what_it_says_of_people(self):
        got = events_of(event1=[], event1_1_exec=[sets('NPC_NAME', 3, 0), sets('NPC_JOB', 3, 2), ('return', 0)],
                        event2=[], event2_1_exec=[sets('MONEY', 3, 1), ('return', 0)])
        self.assertEqual(got, [(1, [[]], [[['NPC_NAME', 3, 0], ['NPC_JOB', 3, 2]]]), (2, [[]], [[]])])

    def test_a_script_with_many_texts(self):
        got = events_of(first=[('push', *('text %d' % k for k in range(300)))],
                        event1=[], event1_1_exec=[sets('RELATE', 7, 1), ('return', 0)])
        self.assertEqual(got, [(1, [[]], [[['RELATE', 7, 1]]])])


# ---- the rules, on a made-up chart ------------------------------------------------------------------------------

def spec():
    sp = F.with_chart(F.spec())
    columns, quest = sp['FLD_questlist']
    columns.append(K.NEXT_B)
    quest[500].update({'next_quest_a': 501, 'GameCondition': 500})
    for row, mission, a, b in ((501, 500, 502, 503), (502, 500, 10000, 0), (503, 500, 0, 10001), (601, 600, 10000, 0),
                               (701, 700, 10000, 0)):
        quest[row].update({'prt_quest_id': mission, 'next_quest_a': a, K.NEXT_B: b})
    quest[502][R.PLAYS[0]], quest[501][R.PLAYS[1]] = 'qev000105.sb', 'QEV000106.sb'
    quest[600]['next_quest_a'], quest[700]['next_quest_a'] = 601, 701
    scenario = sp['FLD_ConditionList_Scenario'][1]
    scenario[300], scenario[301] = {'S_FLG_MIN': 3000}, {'S_FLG_MIN': 4000}
    F.quest_cond(sp, 2, (500, 2, 3), (600, 0, 0))
    F.quest_cond(sp, 3, (700, 0, 0))
    F.quest_cond(sp, 4, (701, 1, 1))
    F.cond(sp, 500, (1, 300))
    F.cond(sp, 501, (2, 2))
    F.cond(sp, 502, (1, 301), (2, 3))
    F.cond(sp, 503, (2, 4))
    F.quest_cond(sp, 5, (600, 0, 3))
    scenario[302], scenario[303] = {'S_FLG_MIN': 100}, {'S_FLG_MIN': 4500}
    F.quest_cond(sp, 6, (601, 2, 3))
    F.cond(sp, 504, (2, 6))
    F.cond(sp, 505, (1, 302), (2, 5))
    F.quest_cond(sp, 7, (500, 1, 1))
    F.cond(sp, 506, (1, 303), (2, 7))
    F.cond(sp, 507, (2, 5))
    sp['FLD_BladeGuidePopList'][1].update({1: {'name': 'OFFER_600', 'gameCondId': 501},
                                           2: {'name': 'OFFER_700', 'gameCondId': 502},
                                           3: {'name': 'ALWAYS_600', 'gameCondId': 505}})       # no offer
    sp['FLD_EventPopList'][1].update({1: {'name': 'QEV000701', 'gameCondId': 503},
                                      2: {'name': 'qev000703', 'gameCondId': 301},
                                      3: {'name': 'qev000704', 'gameCondId': 506},
                                      4: {'name': 'qev000705', 'gameCondId': 507}})
    F.cond(sp, 301, (1, 301))
    sp['0F2D425E'] = ([*R.TALK], {i: dict(zip(R.TALK, r)) for i, r in enumerate((
        ('qev000107', 3, 501, 1, 1),        # while step 501 is under way
        ('qev000602', 3, 600, 0, 1),        # while 600 is on offer
        ('qev000108', 3, 500, 1, 1),        # all through 500
        ('qev000109', 1, 501, 1, 1),        # another kind of check
        ('tev000101', 3, 501, 1, 1),
        ('qev000110', 3, 501, 2, 3),        # once step 501 is done
        ('qev000111', 3, 501, 1, 1), ('qev000111', 3, 502, 1, 1)), 1)})
    sp['npc_relatelist'][1].update({i: {'flagname': 10 + i} for i in range(1, 10)})
    sp['npc_union'][1].update({i: {R.UNION_NAME: 'uni%04d' % (100 + i)} for i in (1, 2, 3)})
    sp['npc_union'][1].update({4: {R.UNION_NAME: 'uni'}, 5: {R.UNION_NAME: 'uni0104x'}})
    return sp


def event(*writes, triggers=None, n=1):
    """One event with one path per list of writes (and checks, made by when())."""
    return n, triggers or [[]], [[list(w) for w in ws] for ws in writes]


def when(kind, row, value, holds=True):
    return ['if', False, [[kind, row, value]], holds]


STORY = SimpleNamespace(played=lambda key: [])


class RulesTest(unittest.TestCase):
    givers = {}      # {mission: the conditions its giver is there at}

    @classmethod
    def setUpClass(cls):
        cls.sp = spec()
        cls.game = savegen.Game(F.tables(cls.sp))
        cls.ms = SimpleNamespace(g=cls.game, rules=rules.MissionRules(cls.game),
                                 offer=lambda mid: cls.givers.get(mid, []))

    def links(self, events):
        return R.Links(self.ms, events=events)

    def values(self, events, done, story=5000, scenes=(), under=()):
        """{pair: value}; done: {mission: its choices}; under: {mission: (choices, steps passed)}."""
        mr = rules.MissionRules(self.game)
        walked = {m: mr.route(m, c) for m, c in done.items()}
        walked.update({m: (mr.route(m, c)[0][:n], 1) for m, (c, n) in dict(under).items()})
        return self.links(events).fired(walked, story, scenes)[1]

    def test_accept_needs_the_mission_taken(self):
        ev = {'qev000601': [event([('RELATE', 1, 2), ('PLAY', 600, 0)], [('RELATE', 2, 2)])]}
        self.assertEqual(self.values(ev, {600: ''}), {1: 2})       # the way that did not take it wrote nothing
        self.assertEqual(self.values(ev, {}, under={600: ('', 0)}), {1: 2})
        self.assertEqual(self.values(ev, {500: ''}), {})

    def test_the_exit_taken_decides(self):
        ev = {'qev000101': [event([('RELATE', 1, 4), ('QUEST_COMP1', 501, 0)],
                                  [('RELATE', 1, 6), ('QUEST_COMP2', 501, 0)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 4})
        self.assertEqual(self.values(ev, {500: 'b'}), {1: 6})

    def test_a_step_with_one_exit_takes_any(self):
        for name in ('QUEST_COMP1', 'QUEST_COMP2', 'QUEST_COMP3'):
            ev = {'qev000103': [event([('RELATE', 1, 3), (name, 503, 0)])]}
            self.assertEqual(self.values(ev, {500: 'b'}), {1: 3})
            self.assertEqual(self.values(ev, {500: 'a'}), {})        # off the route

    def test_one_talk_ends_an_objective(self):
        def one(*ends, need=0):
            """What talks write that end step 701 so: 'QUEST_COMP<objective>', then the checks of the talk."""
            ev = {'qev00080%d' % i: [event([*checks, ('RELATE', i, 3), (name, 701, 0)])]
                  for i, (name, *checks) in enumerate(ends, 1)}
            task = SimpleNamespace(objectives=lambda row: ({rules.ANY: need} if row == 701 else None, []))
            with unittest.mock.patch.object(self.ms, 'rules', task):
                return self.values(ev, {700: ''})
        first, second, third, no = (*(('QUEST_COMP%d' % n,) for n in (1, 2, 3)), when('QUEST', 601, 1))
        self.assertEqual(one(first), {1: 3})
        self.assertEqual(one(first, first, first), {1: 3})
        self.assertEqual(one((*first, no), first, first), {2: 3})            # the first one that can
        self.assertEqual(one(first, second, third), {1: 3, 2: 3, 3: 3})      # an objective each
        self.assertEqual(one(first, second, third, need=1), {1: 3})          # the step needs only one
        self.assertEqual(one((*first, no), second, third, need=1), {2: 3})

    def test_one_event_ends_an_objective(self):
        def one(*checks):
            """The events (numbers) that count when all end step 701, a check each: in one script, in one each."""
            ev = [event([('RELATE', n, 3), ('QUEST_COMP1', 701, 0)], triggers=[[check] if check else []], n=n)
                  for n, check in enumerate(checks, 1)]
            scripts = [{'qev000801': ev}, {'qev00080%d' % n: [e] for n, e in enumerate(ev, 1)}]
            got = [self.values(s, {700: '', 500: ''}) for s in scripts]      # in one script or one each
            return [sorted(x) for x in got]
        now, later, never = when('QUEST', 701, 1), when('QUEST', 701, 2), when('QUEST', 601, 2)
        self.assertEqual(one(None, None, None), [[1], [1]])
        self.assertEqual(one(now, now), [[1], [1]])
        self.assertEqual(one(never, now, None), [[2], [2]])
        self.assertEqual(one(never, later), [[2], [2]])
        self.assertEqual(one(now, later, later), [[1, 2], [1]])      # the talk the player had, back at the step
        self.assertEqual(one(never, never), [[1], [1]])

    def test_an_event_without_a_link_can_end_it(self):
        ev = {'qev000801': [event([('QUEST_COMP1', 701, 0)])],
              'qev000802': [event([('RELATE', 1, 3), ('QUEST_COMP1', 701, 0)])]}
        self.assertEqual(self.values(ev, {700: ''}), {})

    def test_a_talk_that_ends_two_objectives(self):
        ev = {'qev000801': [event([('RELATE', 1, 3), ('QUEST_COMP1', 701, 0)],
                                  [('RELATE', 2, 3), ('QUEST_COMP2', 701, 0)])]}
        task = SimpleNamespace(objectives=lambda row: ({rules.ANY: 1}, []))
        with unittest.mock.patch.object(self.ms, 'rules', task):
            self.assertEqual(self.values(ev, {700: ''}), {1: 3, 2: 3})

    def test_only_the_talk_that_ended_a_step_has_played(self):
        ev = {'qev00080%d' % i: [event([('QUEST_COMP1', 701, 0)])] for i in (1, 2, 3)}
        fired, _ = self.links(ev).fired({700: rules.MissionRules(self.game).route(700, '')}, 5000)
        self.assertEqual([x[2] for x in fired], ['qev000801'])

    def test_a_mission_under_way_has_the_steps_behind_it(self):
        ev = {'qev000102': [event([('RELATE', 1, 3), ('QUEST_COMP1', 501, 0)])],
              'qev000103': [event([('RELATE', 2, 3), ('QUEST_COMP1', 502, 0)])]}
        self.assertEqual(self.values(ev, {}, under={500: ('', 0)}), {})
        self.assertEqual(self.values(ev, {}, under={500: ('', 1)}), {1: 3})

    def test_the_active_step_is_seen_as_one(self):
        ev = {'qev000701': [event([when('QUEST', 502, 1), ('RELATE', 1, 6), ('QUEST_COMP1', 701, 0)],
                                  [when('QUEST', 502, 0), ('RELATE', 1, 5), ('QUEST_COMP1', 701, 0)])]}
        self.assertEqual(self.values(ev, {700: ''}, under={500: ('', 1)}), {1: 6})
        ev = {'qev000701': [event([when('QUEST', 503, 1), ('RELATE', 1, 6), ('QUEST_COMP1', 701, 0)])]}
        self.assertEqual(self.values(ev, {700: ''}, under={500: ('b', 1)}), {1: 6})

    def test_the_last_write_wins(self):
        ev = {'qev000109': [event([('RELATE', 1, 2), ('RELATE', 1, 3), ('QUEST_COMP1', 501, 0)])],
              'qev000102': [event([('RELATE_HIDE', 1, 5), ('QUEST_COMP1', 502, 0)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 5})
        self.assertEqual(self.values({'qev000109': ev['qev000109']}, {500: ''}), {1: 3})

    def test_missions_replay_in_the_order_they_open(self):
        # script names are against the order on purpose
        ev = {'qev000901': [event([('RELATE', 1, 2), ('RELATE', 2, 2), ('QUEST_COMP1', 501, 0)])],
              'qev000801': [event([('RELATE', 1, 3), ('RELATE', 2, 3), ('QUEST_COMP1', 601, 0)])],
              'qev000701': [event([('RELATE', 2, 4), ('QUEST_COMP1', 701, 0)])]}
        self.assertEqual(self.values(ev, {500: '', 600: '', 700: ''}), {1: 3, 2: 4})
        order = self.links({}).order
        self.assertEqual([order(m) for m in (500, 600, 700)], [(3000, 0, 500), (3000, 1, 600), (4000, 0, 700)])
        self.assertEqual(order(K.CHAPTER_ROWS[5])[:2], (F.end_of(5), 0))

    def test_missions_that_need_each_other(self):
        links = self.links({})
        links.offers = {500: [[('quest', 600, 2, 3)]], 600: [[('quest', 500, 2, 3)]]}
        self.assertEqual(links.order(500)[0], 0)
        links = self.links({})
        links.offers = {500: [[('story', 0, 100, 200), ('quest', 600, 2, 3)]],
                        600: [[('story', 0, 50, 200), ('quest', 500, 2, 3)]]}
        self.assertEqual([links.order(m)[:2] for m in (500, 600)], [(100, 0), (100, 1)])

    def test_a_mission_comes_after_one_it_needs_under_way(self):
        links = self.links({})
        links.offers[500] = [[('quest', 700, 1, 3)]]
        self.assertEqual([links.order(m)[:2] for m in (700, 500)], [(4000, 0), (4000, 1)])

    def test_the_first_of_two_offers(self):
        links = self.links({})
        links.offers = {500: [[('story', 0, 3000, 4000)], [('story', 0, 2000, 4000)], [('story', 0, 2500, 4000)]]}
        self.assertEqual(links.order(500)[0], 2000)

    def test_an_offer_under_way_does_not_date_a_mission(self):
        links = self.links({})
        links.offers = {500: [[('story', 0, 100, 200), ('quest', 501, 1, 1)], [('story', 0, 3000, 4000)]]}
        self.assertEqual(links.order(500)[0], 3000)

    def test_a_mission_another_ones_talk_hands_out(self):
        ways = [('PLAY', 800, 0), ('QUEST_COMP1', 701, 0)], [('PLAY', 800, 0), ('PLAY', 500, 0)], [('PLAY', 800, 0)]
        for paths, at in ((ways[:1], (4000, 1)), (ways[1:2], (3000, 1)), (ways, (3000, 1)), (ways[2:], (0, 0)),
                          ([ways[0] + ways[1]], (4000, 1))):
            links = self.links({'qev000801': [event(*paths)]})
            links.offers.pop(800, None)
            self.assertEqual(links.order(800)[:2], at)
        links = self.links({'qev000801': [event([('PLAY', 700, 0), ('PLAY', 500, 0)])]})
        self.assertEqual(links.order(700)[:2], (4000, 0))              # its own offer tells
        links = self.links({'qev000801': [event([('PLAY', 800, 0), ('PLAY', 700, 0)])]})
        links.offers.pop(700)
        self.assertEqual((links.order(800)[:2], links.order(700)[:2]), ((0, 0), (0, 0)))       # neither tells
        links = self.links({'qev000801': [event([('PLAY', 500, 0), ('QUEST_COMP1', 701, 0)])]})
        links.offers.pop(700)
        self.assertEqual(links.order(700)[:2], (0, 0))                 # this one ends it, it doesn't start it
        links = self.links({'qev000801': [event([('PLAY', 800, 0), ('PLAY', 500, 0), ('QUEST_COMP1', 9999, 0)])]})
        links.offers[500] = [[('story', 0, 3500, 9999)], [('story', 0, 3200, 9999)]]
        self.assertEqual(links.order(800)[:2], (3200, 1))              # by its first offer

    def test_a_mission_without_an_offer_opens_when_its_giver_is_there(self):
        self.givers[500] = [501]                        # not asked: 500 has an offer
        self.assertEqual(self.links({}).order(500)[0], 3000)
        for row, mission in ((502, 700), (503, 700)):   # the second also asks for a step of its own
            self.givers[mission] = [row]
            links = self.links({})
            links.offers.pop(mission)
            self.assertEqual(links.order(mission)[:2], {502: (4000, 0), 503: (0, 0)}[row])
        self.givers[600] = [502, 504]
        links = self.links({})
        links.offers.pop(600)
        self.assertEqual(links.order(600)[:2], (4000, 0))
        self.givers[600] = [504]                        # it asks for nothing but a step of its own
        links = self.links({})
        links.offers.pop(600)
        self.assertEqual(links.order(600)[:2], (0, 0))
        self.givers.clear()

    def test_scenes_at_the_story_value_they_leave(self):
        c = SimpleNamespace(first=5001, scenes={'a': {'sets': []}, 'b': {'sets': [5005]}, 'c': {'sets': [5003]}})
        self.assertEqual(R.moments(SimpleNamespace(chapter={5: c}.get), [(5, ['a', 'b', 'c'])]),
                         [((5001, -1, 0, 0), 'a'), ((5005, -1, 0, 1), 'b'), ((5005, -1, 0, 2), 'c')])

    def test_zero_hides_a_link_and_one_never_replaces(self):
        ev = {'qev000101': [event([('RELATE', 1, 6), ('RELATE', 2, 6), ('QUEST_COMP1', 501, 0)])],
              'qev000102': [event([('RELATE', 1, 1), ('RELATE_HIDE', 2, 0), ('RELATE', 3, 1),
                                   ('QUEST_COMP1', 502, 0)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 6, 2: 0, 3: 1})

    def test_answers_that_differ_take_the_highest(self):
        for a, b in ((2, 3), (3, 2)):
            ev = {'qev000101': [event([('RELATE', 1, a), ('QUEST_COMP1', 501, 0)],
                                      [('RELATE', 1, b), ('QUEST_COMP1', 501, 0)], [('QUEST_COMP1', 501, 0)])]}
            self.assertEqual(self.values(ev, {500: ''}), {1: 3})

    def test_a_script_played_when_a_step_ends(self):
        for script, choice, other, state in (('qev000105', '', 'b', 2), ('qev000106', 'b', '', 3)):
            ev = {script: [event([when('QUEST', 501, state), ('RELATE', 1, 6)])]}
            self.assertEqual(self.values(ev, {500: choice}), {1: 6})
            self.assertEqual(self.values(ev, {500: other}), {})

    def test_a_script_played_when_a_step_ends_sees_the_next_one(self):
        for state, some in ((0, {}), (1, {1: 6}), (2, {})):
            ev = {'qev000106': [event([('RELATE', 1, 6)], triggers=[[when('QUEST', 503, state)]])]}
            self.assertEqual(self.values(ev, {}, under={500: ('b', 1)}), some)
            self.assertEqual(self.values(ev, {500: 'b'}), some)
        self.assertEqual(self.values(ev, {}), {})
        ev = {'qev000106': [event([('RELATE', 1, 6)], triggers=[[when('SCENARIO(<=)', 4500, 0)]])]}
        self.assertEqual(self.values(ev, {500: 'b'}), {})                    # it plays then or never

    def test_a_script_an_event_point_plays(self):
        ev = {'qev000701': [event([('RELATE', 1, 6)])], 'qev000702': [event([('RELATE', 1, 4),
                                                                             ('QUEST_COMP1', 701, 0)])]}
        self.assertEqual(self.values(ev, {700: ''}), {1: 4})         # during the step, so before its last talk
        self.assertEqual(self.values(ev, {}, under={700: ('', 0)}), {})      # the player may still have to get there
        self.assertEqual(self.values(ev, {600: ''}), {})

    def test_an_event_point_that_asks_for_no_mission(self):
        def one(*checks):
            return self.values({'qev000703': [event([('RELATE', 1, 6)], triggers=[[*checks]])]}, {700: ''})
        self.assertEqual(one(when('QUEST', 701, 1)), {1: 6})             # the script does
        for checks in ((), (when('QUEST', 601, 0),), (when('QUEST', 701, 0),), (when('QUEST', 701, 1, False),)):
            self.assertEqual(one(*checks), {})

    def test_an_event_that_waits_for_the_active_step(self):
        ev = {'qev000705': [event([('RELATE', 1, 6)], triggers=[[when('QUEST', 502, 1)]])]}
        self.assertEqual(self.values(ev, {}, under={500: ('', 1)}), {})
        self.assertEqual(self.values(ev, {500: ''}), {1: 6})
        ev = {'qev000705': [event([('RELATE', 1, 6)], triggers=[[['if', True, [['QUEST', 502, 1], ['QUEST', 501, 1]],
                                                                 True]]])]}
        self.assertEqual(self.values(ev, {}, under={500: ('', 1)}), {1: 6})      # during the step before it

    def test_an_event_that_waits_for_a_mission(self):
        ev = {'qev000705': [event([('RELATE', 1, 6)], triggers=[[when('QUEST', 500, 1)]])]}
        self.assertEqual(self.values(ev, {}, under={500: ('', 0)}), {})
        self.assertEqual(self.values(ev, {}, under={500: ('', 1)}), {1: 6})
        ev = {'qev000705': [event([('RELATE', 1, 6)], triggers=[[when('QUEST', 501, 2), when('QUEST', 502, 0)]])]}
        self.assertEqual(self.values(ev, {}, under={500: ('', 1)}), {})      # never so: 502 begins as 501 ends
        ev = {'qev000705': [event([('RELATE', 1, 6)], triggers=[[when('QUEST', 500, 2)]])]}
        self.assertEqual(self.links(ev).fired({500: ([], 2)}, 5000)[1], {1: 6})      # done without a step

    def test_an_event_point_that_waits_for_the_story(self):
        ev = {'qev000704': [event([('RELATE', 1, 6)])]}
        for story, some in ((5000, {1: 6}), (4200, {})):
            self.assertEqual(self.values(ev, {}, story, under={500: ('', 1)}), some)

    def test_an_event_point_plays_as_soon_as_it_can(self):
        ev = {'qev000703': [event([('RELATE', 1, 6)], triggers=[[when('QUEST(<=)', 701, 1)]])],
              'qev000702': [event([('RELATE', 1, 4), ('QUEST_COMP1', 701, 0)])]}
        self.assertEqual(self.values(ev, {700: ''}), {1: 4})

    def test_the_scripts_own_checks_count(self):
        ev = {'qev000701': [event([('RELATE', 1, 6)], triggers=[[when('QUEST', 601, 2)]])]}
        self.assertEqual(self.values(ev, {700: '', 600: ''}), {1: 6})
        self.assertEqual(self.values(ev, {700: ''}), {})

    def test_reached_or_done(self):
        for since, some in ((1, {1: 6}), (3, {})):
            ev = {'qev000105': [event([('RELATE', 1, 6)], triggers=[[when('QUEST(<=)', 502, since)]])]}
            self.assertEqual(self.values(ev, {500: ''}), some)

    def test_a_scene_at_its_moment(self):
        ev = {'xs03010100': [event([when('QUEST', 500, 2), ('RELATE', 1, 6)],
                                   [when('QUEST', 500, 0), ('RELATE', 1, 2)])],
              'qev000101': [event([('RELATE', 2, 4), ('QUEST_COMP1', 501, 0)])],
              'xs03020100': [event([('RELATE', 2, 5)])]}
        early, late = ((2990, -1, 0, 0), 'xs03010100'), ((3500, -1, 0, 0), 'xs03010100')
        self.assertEqual(self.values(ev, {500: ''}, scenes=[early]), {1: 2, 2: 4})
        self.assertEqual(self.values(ev, {500: ''}, scenes=[late]), {1: 6, 2: 4})
        self.assertEqual(self.values(ev, {500: ''}, scenes=[((3001, -1, 0, 0), 'xs03020100')]), {2: 5})
        self.assertEqual(self.values(ev, {500: ''}, scenes=[((3000, -1, 0, 0), 'xs03020100')]), {2: 4})

    def test_a_scene_knows_the_story_value(self):
        ev = {'xs03010100': [event([when('SCENARIO(<=)', 3600, 0), ('RELATE', 1, 6)],
                                   [when('SCENARIO(<=)', 3600, 0, False), ('RELATE', 1, 2)])]}
        self.assertEqual(self.values(ev, {}, scenes=[((3500, -1, 0, 0), 'xs03010100')]), {1: 2})

    def test_a_talk_at_an_unknown_story_value(self):
        def one(kind, story, holds=True):
            return self.values({'qev000101': [event([when(kind, story, 0, holds), ('RELATE', 1, 6),
                                                     ('QUEST_COMP1', 501, 0)])]}, {500: ''}, 3500)
        self.assertEqual([one('SCENARIO(<=)', v) for v in (2000, 3200, 3600)], [{1: 6}, {1: 6}, {}])
        self.assertEqual([one('SCENARIO', v) for v in (2000, 3200, 3600)], [{}, {1: 6}, {}])
        self.assertEqual([one('SCENARIO(<=)', v, False) for v in (2000, 3200, 3600)], [{}, {1: 6}, {1: 6}])

    def test_talks_nothing_asks_for_are_left_out(self):
        ev = {n: [event([('RELATE', 1, 6)])] for n in ('qev000109', 'qev000108', 'qev000110', 'tev000101')}
        self.assertEqual(self.values(ev, {500: '', 600: '', 700: ''}), {})

    def test_a_talk_whose_row_names_a_step_or_the_offer(self):
        def one(name, *a, **k):
            return self.values({name: [event([('RELATE', 1, 6)])]}, *a, **k)
        self.assertEqual(one('qev000107', {500: ''}), {1: 6})
        self.assertEqual(one('qev000107', {}, under={500: ('', 0)}), {})     # that talk may still be to come
        self.assertEqual(one('qev000602', {600: ''}), {1: 6})
        self.assertEqual(one('qev000602', {500: ''}), {})

    def test_a_talk_runs_the_event_of_its_step_only(self):
        ev = {'qev000107': [event([('RELATE', 1, 6)], triggers=[[when('QUEST', 501, 1)]]),
                            event([('RELATE', 2, 6)], triggers=[[when('QUEST', 502, 1)]], n=2)]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 6})

    def test_a_talk_counts_once(self):
        ev = {'qev000111': [event([when('QUEST', 501, 1), ('RELATE', 1, 6)],
                                  [when('QUEST', 501, 1, False), ('RELATE', 2, 6)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 6})
        ev = {'qev000107': [event([when('QUEST', 600, 0), ('RELATE', 2, 6), ('PLAY', 700, 0)],
                                  [when('QUEST', 600, 0, False), ('RELATE', 1, 3), ('PLAY', 700, 0)])]}
        self.assertEqual(self.values(ev, {500: '', 600: '', 700: ''}), {1: 3})

    def test_a_talk_on_offer_comes_before_the_mission_starts(self):
        ev = {'qev000602': [event([('RELATE', 1, 6)])], 'qev000601': [event([('RELATE', 1, 5), ('PLAY', 600, 0)])]}
        self.assertEqual(self.values(ev, {600: ''}), {1: 5})
        ev = {'qev000602': [event([('RELATE', 1, 6)], triggers=[[when('QUEST', 600, 0)]])],
              'qev000601': [event([('RELATE', 1, 5), ('PLAY', 600, 0)])]}
        self.assertEqual(self.values(ev, {600: ''}), {1: 5})

    def test_checks_are_judged_at_that_moment(self):
        ev = {'qev000701': [event([when('QUEST', 600, 0), ('RELATE', 1, 7), ('QUEST_COMP1', 701, 0)],
                                  [when('QUEST', 600, 0, False), ('QUEST_COMP1', 701, 0)])]}
        self.assertEqual(self.values(ev, {700: ''}), {1: 7})
        self.assertEqual(self.values(ev, {600: '', 700: ''}), {})
        ev = {'qev000501': [event([when('QUEST', 700, 0), ('RELATE', 1, 7), ('QUEST_COMP1', 601, 0)])]}
        self.assertEqual(self.values(ev, {600: '', 700: ''}), {1: 7})         # 700 is done now, but it came later

    def test_a_check_sees_what_the_talk_did_before_it(self):
        ev = {'qev000601': [event([('PLAY', 600, 0), when('QUEST', 600, 1), when('QUEST', 601, 1), ('RELATE', 1, 2)],
                                  [when('QUEST', 600, 1), ('PLAY', 600, 0), ('RELATE', 2, 2)])]}
        self.assertEqual(self.values(ev, {600: ''}), {1: 2})
        ev = {'qev000101': [event([('QUEST_COMP1', 501, 0), when('QUEST', 501, 2), when('QUEST', 502, 1),
                                   ('RELATE', 1, 4)],
                                  [('QUEST_COMP1', 501, 0), when('QUEST', 501, 3), ('RELATE', 1, 6)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 4})
        ev = {'qev000101': [event([('QUEST_COMP1', 502, 0), when('QUEST', 500, 2), ('RELATE', 1, 4)],
                                  [when('QUEST', 500, 2), ('QUEST_COMP1', 502, 0), ('RELATE', 1, 6)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 4})                  # its last step ends the mission

    def test_a_check_on_another_link(self):
        ev = {'qev000101': [event([('RELATE', 1, 3), ('QUEST_COMP1', 501, 0)])],
              'qev000102': [event([when('RELATE', 1, 3), ('RELATE', 2, 5), ('QUEST_COMP1', 502, 0)],
                                  [when('RELATE', 1, 3, False), ('RELATE', 2, 6), ('QUEST_COMP1', 502, 0)],
                                  [('RELATE', 1, 4), when('RELATE', 1, 3), ('RELATE', 2, 7),
                                   ('QUEST_COMP1', 502, 0)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 3, 2: 5})

    def test_any_and_all(self):
        parts = [['QUEST', 501, 2], ['QUEST', 501, 3]]
        for some, holds, row in ((True, True, 1), (False, False, 2), (True, False, None), (False, True, None)):
            ev = {'qev000102': [event([['if', some, parts, holds], ('RELATE', 1, 5), ('QUEST_COMP1', 502, 0)])]}
            self.assertEqual(self.values(ev, {500: ''}), {1: 5} if row else {})

    def test_what_is_not_known_rules_nothing_out(self):
        for holds in (True, False):
            ev = {'qev000101': [event([when('TRANS', 5, 1, holds), ('RELATE', 1, 5), ('QUEST_COMP1', 501, 0)])]}
            self.assertEqual(self.values(ev, {500: ''}), {1: 5})
        never, unknown = ['QUEST', 501, 3], ['TRANS', 5, 1]
        for some, holds, wrote in ((False, True, {}), (False, False, {1: 5}), (True, True, {1: 5})):
            ev = {'qev000101': [event([['if', some, [never, unknown], holds], ('RELATE', 1, 5),
                                       ('QUEST_COMP1', 501, 0)])]}
            self.assertEqual(self.values(ev, {500: ''}), wrote)

    def test_a_condition_row(self):
        ev = {'qev000101': [event([when('CONDITION', 502, 0), ('RELATE', 1, 5), ('QUEST_COMP1', 501, 0)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 5})             # 700 not started, from story 4000
        self.assertEqual(self.values(ev, {500: ''}, 3900), {})

    def test_an_opening_talk_that_can_end_the_first_step_too(self):
        ev = {'qev000701': [event([('RELATE', 1, 6), ('PLAY', 700, 0)], [('RELATE', 2, 6), ('QUEST_COMP1', 701, 0)])]}
        self.assertEqual(self.values(ev, {}, under={700: ('', 0)}), {1: 6})

    def test_a_step_talk_that_takes_its_own_mission_stays_at_its_step(self):
        ev = {'qev000104': [event([('PLAY', 500, 0), ('RELATE', 1, 6), ('QUEST_COMP1', 502, 0)],
                                  triggers=[[when('QUEST', 502, 1)]])],
              'qev000103': [event([('RELATE', 1, 2), ('QUEST_COMP1', 501, 0)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 6})
        ev = {'qev000104': [event([('PLAY', 500, 0), ('RELATE', 1, 6), ('QUEST_COMP1', 501, 0)])],     # its opening
              'qev000103': [event([('RELATE', 1, 2), ('QUEST_COMP1', 501, 0)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 2})

    def test_people_go_by_the_last_write(self):
        ev = {'qev000101': [event([('NPC_JOB', 101, 3), ('NPC_NAME', 101, 1), ('QUEST_COMP1', 501, 0)],
                                  [('NPC_JOB', 101, 2), ('QUEST_COMP1', 501, 0)])],
              'qev000102': [event([('NPC_JOB', 101, 1), ('NPC_NAME', 101, 0), ('NPC_NAME', 999, 1),
                                   ('NPC_NAME', 102, 1), ('QUEST_COMP1', 502, 0)])]}
        self.assertEqual(self.values(ev, {}, under={500: ('', 1)}), {('NPC_JOB', 101): 3, ('NPC_NAME', 101): 1})
        ev['qev000101'] = [event([('NPC_JOB', 101, 3), ('NPC_JOB', 101, 2), ('QUEST_COMP1', 501, 0)])]
        self.assertEqual(self.values(ev, {}, under={500: ('', 1)}), {('NPC_JOB', 101): 2})
        self.assertEqual(self.values(ev, {500: ''}),
                         {('NPC_JOB', 101): 1, ('NPC_NAME', 101): 0, ('NPC_NAME', 102): 1})     # no 999 in the table

    def test_a_person_with_the_number_of_a_step(self):
        ev = {'qev000101': [event([('NPC_NAME', 502, 1), when('QUEST', 502, 0), ('RELATE', 1, 5),
                                   ('QUEST_COMP1', 501, 0)])]}
        self.assertEqual(self.values(ev, {500: ''}), {1: 5})
        ev = {'qev000101': [event([('NPC_NAME', 502, 1), ('QUEST_COMP1', 501, 0)])]}
        fired, _ = self.links(ev).fired({500: rules.MissionRules(self.game).route(500, '')}, 5000)
        self.assertEqual(len(fired), 1)
        links = self.links({'qev000801': [event([('PLAY', 800, 0), ('NPC_NAME', 500, 1)])]})
        links.offers.pop(800, None)
        self.assertEqual(links.order(800)[:2], (0, 0))

    def test_the_flags(self):
        self.assertEqual((R.PERSON, R.TALK_SEEN), (
            {'NPC_NAME': (1, 1), 'NPC_FACE': (1, 2050), 'NPC_JOB': (8, 3551), 'NPC_CHARA': (8, 1502)}, 37399))
        names = R.talk_files().values()
        self.assertTrue({'qev000101', 'qev300271'} <= {*names})

    def test_a_talk_that_sets_nothing_has_played_too(self):
        ev = {'qev000101': [event([('QUEST_COMP1', 501, 0)])], 'qev000102': [event([('QUEST_COMP1', 502, 0)])],
              'qev000103': [event([when('QUEST', 502, 1), ('QUEST_COMP1', 501, 0)])],       # it can't go that way
              'qev000104': [], 'qev000801': [event([('QUEST_COMP1', 601, 0)])]}
        links = self.links(ev)
        fired, values = links.fired({500: rules.MissionRules(self.game).route(500, '')}, 5000)
        self.assertEqual(([x[2] for x in fired], values), (['qev000101', 'qev000102'], {}))
        self.assertEqual(links.seen, {'qev000101': R.TALK_SEEN, 'qev000102': R.TALK_SEEN + 1,
                                      'qev000103': R.TALK_SEEN + 2, 'qev000104': R.TALK_SEEN + 3,
                                      'qev000801': R.TALK_SEEN + 4})

    def test_a_talk_that_takes_two_missions_plays_once(self):
        both = [('RELATE', 1, 6), ('PLAY', 500, 0), ('PLAY', 800, 0)]
        ev = {'qev000801': [event(both)], 'qev000101': [event([('RELATE', 1, 3), ('QUEST_COMP1', 501, 0)])]}
        links = self.links(ev)
        links.offers.pop(800, None)
        walked = {500: rules.MissionRules(self.game).route(500, ''), 800: ([], 2)}
        fired, values = links.fired(walked, 5000)
        self.assertEqual(([x[1:3] for x in fired], values), ([('accept', 'qev000801'), ('step', 'qev000101')], {1: 3}))
        links = self.links({**ev, 'qev000801': [event([('RELATE', 1, 6), ('PLAY', 500, 0)],
                                                      [('RELATE', 1, 5), ('PLAY', 700, 0)])]})
        walked[700] = rules.MissionRules(self.game).route(700, '')
        self.assertEqual(links.fired(walked, 5000)[1], {1: 5})         # two talks: it takes one of them each time

    def test_a_pair_the_table_does_not_have(self):
        ev = {'qev000101': [event([('RELATE', 99, 6), ('QUEST_COMP1', 501, 0)])]}
        self.assertEqual(self.values(ev, {500: ''}), {})


# ---- in a state -------------------------------------------------------------------------------------------------

def talk(*body):
    return sb_fixture.program({'event1': [], 'event1_1_exec': [*body, ('return', 0)]}, locals={'event1': [1]})


class StateTest(LT.LearnCase):
    """Pair 8 is set to 5 and then 6 by scenes of chapter 5, pair 9 to 2 by the first step of mission 700."""
    @classmethod
    def setUpClass(cls):
        super().setUpClass()
        sp = F.with_chart(LT.spec())
        sp['npc_relatelist'][1].update({i: {'flagname': 600 + i, R.PEOPLE[0]: 20 + i, R.PEOPLE[1]: 40 * (i < 9)}
                                        for i in (5, 7, 8, 9)})
        sp['npc_union'][1].update({i: {R.UNION_NAME: 'uni%04d' % n}
                                   for i, n in ((22, 22), (29, 77), (30, 78))})
        F.cond(sp, 712, (1, 700), (2, 710))
        sp['FLD_BladeGuidePopList'][1][1] = {'name': 'OFFER_710', 'gameCondId': 712}
        sp['FLD_ConditionList_Scenario'][1][700] = {'S_FLG_MIN': 5010}      # 710 comes after those scenes
        files = {'script/jp/%s.sb' % n: b for n, b in {
            'xs05010000': talk(sets('NPC_NAME', 22, 1), sets('NPC_NAME', 99, 1),
                               sets('RELATE_HIDE', 8, 5), sets('RELATE_HIDE', 7, 1),
                               sets('SCENARIO', 5005, 0), sets('QUEST_COMP1', 33, 0)),
            'xs05030100': talk(sets('RELATE_HIDE', 8, 6), sets('SCENARIO', 5008, 0), sets('QUEST_COMP1', 36, 0)),
            'xs05060000': LT.scene(5007, more=[sets('RELATE_HIDE', 5, 2)]),      # in no event of its own
            'qev000001': talk(sets('RELATE', 9, 7)),      # nothing asks for it
            'qev000101': talk(sets('RELATE', 9, 2), sets('NPC_NAME', 78, 1), sets('NPC_JOB', 77, 3),
                              sets('QUEST_COMP1', 701, 0)),
            'qev000102': talk(sets('RELATE', 9, 3), sets('NPC_NAME', 77, 0),
                              sets('RELATE_HIDE', 7, 0), sets('QUEST_COMP1', 702, 0)),
            'qev000103': talk(sets('RELATE', 9, 4), sets('QUEST_COMP2', 703, 0)),
            'qev000104': talk(sets('RELATE', 8, 7), sets('RELATE_HIDE', 7, 0), sets('QUEST_COMP1', 711, 0))}.items()}
        cls.sp, cls.files = sp, {'bdat/us/common_ms.bdat': MT.text(MT.NAMES), **LT.FILES, **files}
        cls.folder = F.fake_game(cls.dir / 'chart', sp, cls.files)

    def shown(self, *args):
        flags, _, grants, _ = self.made(*args)
        return {i: flags.get((4, 600 + i)) for i in (7, 8, 9)}, [x for x in grants if 'RELATE' in x], flags

    def test_scenes_and_missions(self):
        links, grants, flags = self.shown('--after', '5', '--missions', '700')
        self.assertEqual((links, grants), ({7: 1, 8: 6, 9: 3}, ['status RELATE_HIDE 5 2']))
        self.assertEqual({k for k in flags if k[0] == 1 and k[1] in range(21, 60)},
                         {(1, 1 + r) for r in (22, 27, 28, 29, 30, 40)})
        self.assertNotIn((1, 1), flags)         # pair 9 has one person

    def test_talks_and_people(self):
        for off in ((), ('--links', 'off')):
            _, _, flags = self.shown('--after', '5', '--missions', '700', *off)
            self.assertEqual({k[1] - R.TALK_SEEN for k in flags if k[0] == 1 and 0 <= k[1] - R.TALK_SEEN < 5}, {1, 2})
            self.assertEqual([flags.get((1, 1 + r)) for r in (22, 30)], [1, 1])
            self.assertEqual(flags.get((8, R.PERSON['NPC_JOB'][1] + 29)), 3)
            self.assertFalse(flags.get((1, 1 + 29)))        # pair 9 joins them, but they turned out to be somebody else
        grants = self.made('--after', '5', '--missions', '700')[2]
        self.assertEqual([x for x in grants if 'NPC_' in x], ['status NPC_NAME 99 1'])     # not one of the table

    def test_off_leaves_the_scenes_own(self):
        links, grants, flags = self.shown('--after', '5', '--missions', '700', '--links', 'off')
        self.assertEqual(links, {7: None, 8: None, 9: None})
        self.assertEqual(sorted(grants), ['status RELATE_HIDE 5 2', 'status RELATE_HIDE 7 1', 'status RELATE_HIDE 8 6'])
        self.assertNotIn((1, 41), flags)         # nobody but those the talks name

    def test_a_mission_moves_a_scenes_link_on(self):
        self.assertEqual(self.shown('--after', '5', '--missions', '710')[0][8], 7)

    def test_a_link_hidden_again(self):
        self.assertEqual(self.shown('--after', '5')[0][7], 1)
        self.assertEqual(self.shown('--after', '5', '--missions', '710')[0][7], 0)
        self.assertEqual(self.shown('--after', '5', '--missions', '710', '--links', '7')[0][7], 1)

    def test_links_asked_for(self):
        links, _, _ = self.shown('--after', '5', '--missions', '700', '--links', '7,8,9')
        self.assertEqual((links[8], links[9]), (6, 3))
        links, _, flags = self.shown('--after', '4', '--links', '9')
        self.assertEqual((links, (1, 30) in flags, (1, 29) in flags), ({7: None, 8: None, 9: 1}, True, False))

    def test_the_choices_and_a_mission_in_progress(self):
        self.assertEqual(self.shown('--after', '5', '--missions', '700:b')[0][9], 4)
        for step, value in (('1', None), ('2', 2), ('3', 3), ('4', 3)):
            self.assertEqual(self.shown('--mission', '700', '--step', step)[0][9], value)

    def test_a_damaged_script_is_one_line(self):
        whole, path = type(self).folder, 'script/jp/qev000105.sb'
        self.addCleanup(setattr, type(self), 'folder', whole)
        for k, body in enumerate(([sets('RELATE', 9, 200)], [('until', [('m.result',)])], [('return', 'x')],
                                  [('m.x',), ('push', 'x'), ('op', 'PLUGIN', 0)])):
            type(self).folder = F.fake_game(self.dir / ('chart-damaged%d' % k), self.sp, {
                **self.files, path: talk(*body)})
            self.assertIn(path + ' in the game files is damaged', self.refused('--after', '4'))
        self.made('--after', '4', '--learned', 'off')

    def test_only_its_own_scenes_are_read(self):
        asked = []
        with unittest.mock.patch.object(R, 'read_events', lambda ms, scenes: asked.append([*scenes]) or {}):
            self.made('--after', '4')
            self.made('--after', '5')
        self.assertFalse([n for n in asked[0] if n[:4] == 'xs05'])
        self.assertTrue([n for n in asked[1] if n[:4] == 'xs05'])

    def test_the_note(self):
        notes = self.made('--after', '5', '--missions', '700')[3]
        self.assertIn('2 mission talks played, 2 people known from talks and scenes, 3 links shown on the '
                      'Affinity Chart; 3 of the named settings of the story scenes are in these', str(notes))

    def test_no_scripts_no_links(self):
        self.assertEqual(self.shown('--after', '5', '--missions', '700', '--learned', 'off')[0][9], None)


if __name__ == '__main__':
    unittest.main()
