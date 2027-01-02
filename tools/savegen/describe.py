"""Describes a save as a recipe: reads how far a save is, out of a game data dump or a player's log, and writes the
recipe whose state comes closest to it (docs/save-generator.md, "A recipe from a save or a log").

    python tools/savegen/describe.py --game <game folder> gamedata-world-<time>-<n>.bin --out bug.json
    python tools/savegen/describe.py --game <game folder> <xcx.log | bug-report.zip | crash.txt> --out bug.json

The file is a dump of the game data object (runtime/save_meta.c, XCX_SAVE_META=1) or anything tools/state_log.py reads.
A log has the flags and a few fields, but no items, gear, Skells or probe types.

The recipe has only what savegen.py's options can say. It is made into a state before it is written, so savegen.py takes
it, and that state is held against the save: the output says how many of the save's flag values it gives, and what is
known to differ; --report lists every value. Characters' and Skells' names are never copied, and nothing of
the file's name or path is written, so a recipe says nothing about whose save it was.
"""
import argparse
import contextlib
import io
import json
import math
import re
import struct
import sys
import zipfile
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import readback  # noqa: E402
import state_log  # noqa: E402  (readback puts tools/ on the path)
import cleared  # noqa: E402
import compare  # noqa: E402
import fields  # noqa: E402
import missions  # noqa: E402
import places  # noqa: E402
import points  # noqa: E402
import savegen  # noqa: E402
import shopgear  # noqa: E402
import world  # noqa: E402
from didyoumean import UsageError, fail  # noqa: E402
from gameconst import (  # noqa: E402
    BEFORE_ANY_POINT, BOX_OPENED, CHAPTER_ROWS, CHAR_LEVEL, CHAR_NAME_BASE, CHAR_SIZE, COLLECT_REGISTERED,
    END_STORY_OVERRIDE, FLAG_COLS, FLIGHT_FLAG, FN_SITES, LICENSE_MISSION, MEMBER_NAMES, MISSION_INDEX, PROLOGUE_ROW,
    REWARD_CLAIMED, STEP_INDEX, STORY_OPEN, STORY_RECRUITS, TAKEN_BASE)
from grants import DEF_FRAME, EQUIP_SLOT, KINDS, TABLES, Grants  # noqa: E402

STORY = state_log.STORY
STARTED = 1001                  # the story value the earliest state has: the prologue is over
PROBE_ITEM, KEY_ITEM = KINDS['probe'], KINDS['key']
KIND_NAMES = {typ: kind for kind, typ in reversed(KINDS.items())}
PLACE_TYPE = {place: typ for typ, place in EQUIP_SLOT.items()}
SKELL_OWNER = 1                 # a hangar record's byte with the character the Skell is assigned to, 0 for Cross
STANDS, TIME = 0x95560, 0x95630         # where a save was made: f32 x, y, z; u32: minute from bit 6, hour from 12
# DEF_DlList's columns with the parts of a preset: armor of the types 10 to 14, and weapons, whose types go by
# their place
SKELL_ARMOR = '42F60B34', '4EC620E2', '7292E6EA', '5CA6FB37', '5B6D669C'
SKELL_WEAPONS = ('B84CBD88', 'D400EEA6', '4CC6A419', '936D1F8F', '41A393F9', '2306B936', 'BFAE3955', '8C85FC0E',
                 'FD5A35A7', 'C7EAA36F')
SKELL_WEAPON_TYPES = range(15, 20)
TYPE_65, NEW_GAME_65 = 65, 103               # the items readback.items has not, and how many of them a new game has
MAP_NAME = re.compile(r'[A-Za-z0-9_]{1,8}')
# What a log can say of its snapshot, in our words: the rest of such a line is not passed on
NOTES = {'state-loading:': 'a save was being loaded', 'state-gap:': 'some changes before the crash are not in the log',
         'state-store:': 'a later snapshot was not written, so this may be older than it seems'}
OFF = re.compile(r'state_log: off on game (\S+)')       # runtime/state_log.c, on any other version
VERSION = re.compile(r'[0-9]{1,4}(\.[0-9]{1,4}){1,3}')
WHEN = re.compile(r'last|crash|t=[0-9]+(\.[0-9]+)?')


# ---- reading -------------------------------------------------------------------------------------------------------

def read(path, when='last'):
    """(the save's state_log.State, the whole dump or None for a log)."""
    if not WHEN.fullmatch(when):
        fail('--when %s: last, crash or t=<seconds>' % when)
    try:
        data = Path(path).read_bytes()
        whole = zipfile.is_zipfile(path)
        log = whole or b'\0' not in data[:4096]
        tries = state_log.read_inputs(path, when) if log else ()
    except OSError as e:
        fail('cannot read the save or log: %s' % (e.strerror or 'the zip is damaged'))
    except Exception:       # a damaged zip can give many kinds, and what they say can quote the file
        fail('cannot read the save or log: the zip is damaged, has a password, or is packed in a way Python '
             'can\'t read')
    except state_log.Refused as e:
        fail(str(e))
    except SystemExit:
        fail('the zip has neither logs/xcx.log nor crash.txt')
    if data[:2] == b'PK' and not whole:
        fail('the zip is cut short or damaged')
    if not log:
        return from_dump(data, when), data
    why = ''
    for lines, _ in tries:
        try:
            st = state_log.parse(lines, when)
        except state_log.Refused as e:
            why = why or str(e)
            continue
        except SystemExit as e:
            other = next((m.group(1) for m in map(OFF.search, lines) if m), None)
            why = why or ('the log is of %s, and only 2.0.0 writes its state there' % (
                'game version %s' % other if VERSION.fullmatch(other) else 'another game version') if other else
                'no readable state-store snapshot%s' % ('' if when == 'last' else ' before ' + when)
                if str(e).startswith('no readable') else
                'the log has its state in a layout that this version of the tool does not read')
            continue
        except (ValueError, OverflowError, struct.error):
            why = why or 'the state lines in the log are damaged'
            continue
        check(st, 'the log')
        st.notes = [text for key, text in NOTES.items() if any(n.startswith(key) for n in st.notes)]
        if st.live and not MAP_NAME.fullmatch(st.live['map']):
            st.live['map'] = '?'
        if not all(map(math.isfinite, st.live.get('pos', ()))):
            st.live = {}
        return st, None
    fail('%s. What a log needs for this is in docs/state-log.md' % why)


def from_dump(data, when):
    if len(data) < readback.SIZE:
        fail('%d bytes, not a whole game data dump (%d), nor a log' % (len(data), readback.SIZE))
    if when != 'last':
        fail('--when goes with a log: a dump is of one moment')
    st = readback.state(data)
    st.records[0] = data        # so that field() reads all of it
    check(st, 'the dump')
    pos, time = struct.unpack_from('<3f', data, STANDS), struct.unpack_from('<I', data, TIME)[0]
    if any(pos) and all(map(math.isfinite, pos)):
        st.live = {'pos': [round(x, 1) for x in pos], 'minutes': (time >> 12 & 31) * 60 + (time >> 6 & 63)}
    return st


def check(st, what):
    level = st.field(CHAR_NAME_BASE + CHAR_LEVEL, '<H')
    if not st.value(*STORY) or not level or not 1 <= level[0] <= savegen.LEVEL_MAX:
        fail('%s has no save of the 2.0.0 game in it: story %d, Cross at level %s' % (
            what, st.value(*STORY), level[0] if level else '?'))


def character(st, who, offset, fmt='<H'):
    """A field of a character, or 0 where the log has none."""
    value = st.field(CHAR_NAME_BASE + who * CHAR_SIZE + offset, fmt)
    return value[0] if value else 0


# ---- describing ----------------------------------------------------------------------------------------------------

def build(game, game_dir, recipe):
    """The state savegen.py makes of a recipe, without its notes: they come each time, and the summary says more."""
    a = savegen.build_parser().parse_args(['--game', game_dir, 'state'])
    try:
        with contextlib.redirect_stderr(io.StringIO()):
            savegen.apply_recipe(a, recipe)
            return savegen.make_state(game, a)
    except UsageError as e:
        print('savegen: %s' % e, file=sys.stderr)
        raise


def refusal(game, game_dir, recipe):
    """Why savegen.py does not take a recipe, or None."""
    try:
        with contextlib.redirect_stderr(io.StringIO()):
            build(game, game_dir, recipe)
    except UsageError as e:
        return str(e).split('\n')[0]
    return None


class Description:
    """A save in the generator's terms. `recipe`: the keys; `left`: what they leave out, as lines; `state`: the
    savegen.State of the recipe."""

    def __init__(self, game, game_dir, save, dump=None, mission=None, name='described'):
        self.g, self.dir, self.save, self.dump = game, game_dir, save, dump
        self.ms = missions.Missions(game, game_dir)
        self.rules = self.ms.rules
        self.story = save.value(*STORY)
        self.cleared = bool(save.value(*cleared.CLEARED))
        self.left, self.stands, self.refused = [], None, {}
        self.recipe = {'name': name, 'about': 'Described from a %s' % ('save' if dump else 'log')}
        self.finished = self.in_state(lambda v: v >= 2)
        self.under_way = self.in_state(lambda v: v == 1)
        self.where()
        if self.story >= STARTED:
            self.members()
            self.characters()
            self.map()
            self.side_missions()
            self.mission_in_progress(mission)
        elif mission not in (None, 'none'):
            fail('--mission: the save is in the prologue')
        self.state = build(game, game_dir, self.recipe)
        if self.story >= STARTED:
            self.complete()
        self.leftovers()

    def in_state(self, test):
        """The missions in a state, by number. Some share one: then it is those that were taken, or had a step taken or
        finished, and where nothing tells, the first."""
        sharing = {}
        for mid, r in sorted(self.g.q.items()):
            if not r['prt_quest_id'] and r[MISSION_INDEX] and test(self.save.value(2, r[MISSION_INDEX])):
                sharing.setdefault(r[MISSION_INDEX], []).append(mid)
        taken = lambda row: self.save.value(1, TAKEN_BASE + row)
        steps = lambda mid: [s['_id'] for s in self.g.steps.get(mid, ())]
        out = []
        for mids in sharing.values():
            marked = [m for m in mids if taken(m) or any(map(taken, steps(m)))]
            played = [m for m in mids if any(self.step_or_mission(row) for row in steps(m))]
            out += mids if len(mids) == 1 else marked or played or mids[:1]
        return sorted(out)

    def where(self):
        """`after` or `at`: the chapters the save has behind it, or the point inside one it stands at or has passed."""
        r, ends = self.recipe, self.g.chapter_end
        self.after, self.at = 0, None
        if self.story < STARTED:
            r.update(after='0')
            self.left.append('the save is in the prologue (story %d), and the earliest state is the one right after '
                             'it: nothing else of the save is in the recipe' % self.story)
            return
        if self.story > max(ends.values()):
            fail('story value %d is past the end of the 2.0.0 game' % self.story)
        self.after = max((k for k in CHAPTER_ROWS if self.story >= ends[k]), default=0)
        end = ends.get(self.after, STARTED)
        if self.cleared and self.story == cleared.rewritten(self.g.t)[cleared.STORY]:
            self.after = cleared.LAST
        elif self.story > END_STORY_OVERRIDE.get(end, end):
            self.at = self.point(min(k for k in CHAPTER_ROWS if k > self.after))
        if self.cleared and self.after != cleared.LAST:
            self.left.append('the game was finished before, and chapter 13 is being played again')
        if self.at:
            r['at'] = self.at['name']
        else:
            r['after'] = '%g' % self.after
        r['next'] = 'off'               # the missions done are all named

    def point(self, key):
        """The chapter's point the save stands at, else the last one it has passed, or None."""
        steps = [s['_id'] for s in self.g.chain(CHAPTER_ROWS[key])]
        active = max((i for i, s in enumerate(steps) if self.save.value(2, self.g.q[s][STEP_INDEX]) == 1),
                     default=len(steps))
        found = [(steps.index(p['row']), p['story'], sum(self.save.value(1, i) == v for i, v in p['flags'].items()),
                  -len(p['flags']), -n, p) for n, p in enumerate(points.Chapter(self.ms, key).points)
                 if p['story'] <= self.story and steps.index(p['row']) <= active]
        best = max(found, key=lambda x: x[:-1], default=(None,))[-1]
        if not best:
            self.stands = ('the save is at story %d, before the first point of chapter %g: the recipe stands at the '
                           'end of the one before' % (self.story, key))
        elif best['story'] != self.story or active < len(steps) and best['row'] != steps[active]:
            self.stands = ('the save is at story %d%s of chapter %g; the last point before that is %s, at story %d' % (
                self.story, '' if active == len(steps) else ', step row %d,' % steps[active], key, best['name'],
                best['story']))
        return best

    def joined(self, pc):
        """Whether what lists a member in Active Members holds in the save."""
        kinds = self.g.parts(self.g.members[pc]['in_cond'])
        for ty, sub in kinds:
            if ty == 1:
                ok = sub['S_FLG_MIN'] <= self.story <= (sub['S_FLG_MAX'] or STORY_OPEN)
            elif ty == 2:
                ok = all(lo <= self.step_or_mission(q) <= hi for q, lo, hi in self.g.quest_slots(sub))
            elif ty == 4:
                ok = self.save.value(sub[FLAG_COLS[0]], sub[FLAG_COLS[1]]) == sub[FLAG_COLS[2]]
            else:
                ok = False
            if not ok:
                return False
        return bool(kinds)

    def state_index(self, row):
        r = self.g.q[row]
        return r[STEP_INDEX if r['prt_quest_id'] else MISSION_INDEX]

    def step_or_mission(self, row):
        index = self.state_index(row)
        return self.save.value(2, index) if index else 0

    def members(self):
        self.roster = [pc for pc in sorted(self.g.members) if pc in MEMBER_NAMES and self.joined(pc)]
        # These come and go with the story value: one that is not there now says nothing of the save.
        follows = {pc for pc, m in self.g.members.items() if {ty for ty, _ in self.g.parts(m['in_cond'])} == {1}}
        natural = [pc for pc, ch in STORY_RECRUITS.items() if ch <= self.after or self.at and pc in BEFORE_ANY_POINT]
        there = [pc for pc in natural if pc in follows or pc in self.roster]
        self.along = {*self.roster, *there, *BEFORE_ANY_POINT}      # those two are there before they join
        named = ['natural'] if there == natural else [MEMBER_NAMES[pc] for pc in there]
        named += [MEMBER_NAMES[pc] for pc in self.roster if pc not in natural and pc not in follows]
        self.recipe['members'] = named

    def characters(self):
        """Levels, classes, hearts, the party and the amounts."""
        r, s = self.recipe, self.save
        level = character(s, 0, CHAR_LEVEL)
        r['level'] = str(level)
        others = [MEMBER_NAMES[pc] for pc in self.roster if character(s, pc, CHAR_LEVEL) != level]
        if others:
            self.left.append('everyone gets the level of Cross, %d; in the save these have another: %s' % (
                level, ', '.join(others)))
        r['flight'] = bool(s.value(1, FLIGHT_FLAG))
        for key, offset, most in (('funds', fields.FUNDS, fields.AMOUNT_MAX),
                                  ('miranium', fields.MIRANIUM, fields.AMOUNT_MAX),
                                  ('tickets', fields.TICKETS, fields.TICKETS_MAX)):
            value = s.field(offset, '<I')
            if value:
                r[key] = self.at_most(key, value[0], most)
        division = s.field(fields.DIVISION, '<B')
        if division and 1 <= division[0] <= fields.DIVISIONS:
            r['division'] = division[0]
        elif division and division[0]:
            self.left.append('division %d, which is none of the game' % division[0])
        there = dict.fromkeys(pc for pc in s.party() if pc)
        party = [pc for pc in there if pc in MEMBER_NAMES]
        if len(party) < len(there):
            self.left.append('%d in the party who are no members --party knows' % (len(there) - len(party)))
        guests = [MEMBER_NAMES[pc] for pc in party if pc not in self.along]
        if guests:
            self.left.append('in the party without having joined, so as the game first has them: '
                             + ', '.join(guests))
        r['party'] = [MEMBER_NAMES[pc] for pc in party] or 'solo'
        hearts = {pc: character(s, pc, fields.AFF_LEVEL, '<B') for pc in self.roster}
        hearts = {MEMBER_NAMES[pc]: self.at_most('affinity', n, 50) / 10 for pc, n in hearts.items() if n}
        if hearts:
            r['affinity'] = hearts
        self.classes()

    def at_most(self, what, value, most):
        if value > most:
            self.left.append('%s: %d in the save, %d in the recipe, the most it takes' % (what, value, most))
        return min(value, most)

    def classes(self):
        s, out = self.save, {}
        cls, rows = character(s, 0, fields.CLASS, '<B'), fields.class_rows(self.g.t)
        if cls in rows:
            top = rows[cls]['MaxLevel'] or 10
            out = {'cross': cls, 'cross_rank': max(1, self.at_most("Cross's class rank", character(
                s, 0, fields.RANK), top))}
            path = fields.class_path(rows, cls)
            opened = {rows[k][c] for k in path[:-1] for c in fields.PROMOTIONS}
            had = [k for k in rows if k not in path and (s.field(
                fields.CROSS_CLASSES + (k - 1) * fields.CROSS_CLASS_ROW, '<H') or (0,))[0] > (k in opened)]
            if had:
                self.left.append("ranks in %d classes of Cross beside the way to class %d" % (len(had), cls))
        elif cls:
            self.left.append("Cross's class %d, which is no class of the game" % cls)
        for pc in self.roster:
            rank = character(s, pc, fields.RANK)
            if rank:
                out[MEMBER_NAMES[pc]] = self.at_most("%s's class rank" % MEMBER_NAMES[pc], rank, fields.MEMBER_RANK_MAX)
        if out:
            self.recipe['class'] = out

    def map(self):
        """Probes, tyrants and the Collectopedia. A log has no probe types: a site's hex shows that it has one."""
        w, r = world.World(None, self.g.t), self.recipe
        probes = {}
        if self.dump:
            known = self.g.t.by_id('ITM_BeaconList')
            for site, row in world.SITE_ROWS.items():
                probe = self.dump[FN_SITES + 3 * row]
                if probe < 0x80 and probe in known:
                    probes[site] = probe
        else:
            for zone in world.CONTINENTS.values():
                for h in self.g.t.rows(world.HEX_TABLES[zone], ['flg_open', 'seg_type', 'fieldLoc_id']):
                    if h['seg_type'] == world.SITE and self.save.value(1, h['flg_open']):
                        probes[w.site_at[h['fieldLoc_id']]] = world.BASIC
            if probes:
                self.left.append('which probe is at the %d FrontierNav sites: a log does not say, so the recipe has '
                                 'basic ones' % len(probes))
        r['gates'] = 'off'              # the sites and tyrants are all named
        r['fn_sites'] = ['only'] + ['%d' % s if p == world.BASIC else '%d=%d' % (s, p)
                                    for s, p in sorted(probes.items())]
        self.beaten = {s['flg_evt_stat']: s['evt_clear_value1'] for s in w.segments.values()
                       if s['evt_clear_type'] == world.TYRANT_CLEARS and s['flg_evt_stat']
                       and self.save.value(2, s['flg_evt_stat']) == world.CLEARED}
        if self.beaten:
            r['tyrants'] = sorted({*self.beaten.values()})
        registered = [i for i in sorted(self.g.t.by_id(TABLES[27])) if i and self.save.value(1, COLLECT_REGISTERED + i)]
        if registered:
            r['collectopedia'] = registered

    def choices(self, mid):
        """The letters of the exits a mission's finished steps were left by, up to the last b."""
        letters = []
        while True:
            route, _ = self.rules.route(mid, ''.join(letters))
            both = self.rules.decisions(route)
            if len(letters) == len(both):
                return ''.join(letters).rstrip('a')
            letters.append('b' if self.step_or_mission(both[len(letters)]) == 3 else 'a')

    def side_missions(self):
        """The finished missions the generator takes, all of them named."""
        later = {self.g.q[row][MISSION_INDEX] for key, row in CHAPTER_ROWS.items() if key > self.after}
        reset = cleared.missions_reset(self.g) if self.after == cleared.LAST else set()
        named, odd = [], []
        for mid in self.finished:
            if mid == PROLOGUE_ROW or mid in CHAPTER_ROWS.values() and self.g.q[mid][MISSION_INDEX] not in later:
                continue
            if mid in reset or self.g.q[mid][MISSION_INDEX] in later:
                odd.append(mid)
                continue
            letters = self.choices(mid)
            named.append('%d:%s' % (mid, letters) if letters else mid)
        if named:
            self.recipe['missions'] = named
        if odd:
            self.left.append('finished missions no state has at this point of the story: %s' % numbers(odd))

    def mission_in_progress(self, asked):
        """`mission` and where it stands: the one asked for, else the last one taken that the generator can have in
        progress. At a point inside a chapter there is none, as the two don't go together."""
        open_ = [mid for mid in self.under_way if mid not in (PROLOGUE_ROW, *CHAPTER_ROWS.values())]
        if asked and asked != 'none':
            mid = self.ms.resolve(asked)
            if mid not in open_:
                fail('--mission: mission %d is not in progress in the save%s' % (
                    mid, ' (%s)' % numbers(open_) if open_ else ''))
            if self.at:
                self.recipe['after'] = '%g' % self.after
                del self.recipe['at']
                self.at = self.stands = None
                self.left.append('the chapter in progress: a recipe has either that or a mission in progress')
                self.members()
            why = self.take(mid)
            if why:
                fail('--mission %d: the generator can\'t have it in progress here: %s' % (mid, why))
        elif open_ and not asked and not self.at:
            taken = self.save.accepted()
            order = {mid: n for n, mid in enumerate(taken)}
            for mid in sorted(open_, key=lambda m: order.get(m, -1), reverse=True):
                why = self.take(mid)
                if not why:
                    break
                self.refused[mid] = why
        self.open = open_

    def take(self, mid):
        """Put a mission in progress into the recipe; the reason where the generator refuses it."""
        letters = self.choices(mid)
        route = [row for row, _ in self.rules.route(mid, letters)[0]]
        step = next((row for row in route if self.step_or_mission(row) == 1), None)
        if not step:
            return 'none of the steps on its way is active'
        keys = {'mission': str(mid), 'step': 'r%d' % step}
        if letters:
            keys['choices'] = list(letters)
        kills = [str(min(self.save.value(8, o['counter']), o['count'])) if o['kind'] == 'fight' and o['counter'] else ''
                 for o in self.ms.objectives(step)]
        if any(k not in ('', '0') for k in kills):
            keys['objectives'] = ','.join(kills)
        quick = {k: v for k, v in self.recipe.items() if k in ('after', 'members', 'next', 'missions', 'flight')}
        why = refusal(self.g, self.dir, {**quick, 'learned': 'off', 'gates': 'off', **keys})
        if not why:
            self.recipe.update(keys)
        return why

    # what is added once the state shows what it has by itself

    def complete(self):
        """Affinity Chart links, and from a dump the items, gear and Skells, as far as the state lacks them."""
        links = [r['_id'] for r in self.g.t.rows('npc_relatelist', ['flagname']) if r['flagname']
                 and self.save.value(4, r['flagname']) and not self.state.flags.get((4, r['flagname']))]
        if links:
            self.recipe['links'] = links
        if self.dump:
            self.skells()
            self.gear_and_items()
        else:
            self.left.append('items, gear and Skells: a log does not have them')
        self.state = build(self.g, self.dir, self.recipe)
        bag = sum(g.startswith('bag:') for g in self.recipe.get('gear', ()))
        over = min(len(self.state.grants) - savegen.DEV_GRANT_MAX, bag)
        if over > 0:                    # the pieces nobody wears go first: they are last in the list
            self.recipe['gear'] = self.recipe['gear'][:-over]
            self.left.append('%d pieces of gear in the item box: a state takes only %d grants' % (
                over, savegen.DEV_GRANT_MAX))
            self.state = build(self.g, self.dir, self.recipe)
        for key in 'links', 'collectopedia':    # no save needs more without these
            if len(self.state.lines()) - 1 > savegen.DEV_STATE_MAX and key in self.recipe:
                self.left.append('the %d %s: a state takes only %d settings' % (len(self.recipe.pop(key)), {
                    'links': 'Affinity Chart links', 'collectopedia': 'things in the Collectopedia'}[key],
                    savegen.DEV_STATE_MAX))
                self.state = build(self.g, self.dir, self.recipe)
        for what, n, most in (('dev state settings', len(self.state.lines()) - 1, savegen.DEV_STATE_MAX),
                              ('grants', len(self.state.grants), savegen.DEV_GRANT_MAX)):
            if n > most:
                fail('the recipe of this save needs %d %s, and the game takes %d' % (n, what, most))

    def skells(self):
        parked = readback.skells(self.dump)
        if LICENSE_MISSION not in self.finished:
            if parked:
                self.left.append('%d Skells: the save has them without the Skell License' % len(parked))
            return
        presets = {}
        for p, r in sorted(self.g.t.by_id('DEF_DlList', [DEF_FRAME]).items()):
            presets.setdefault(r[DEF_FRAME], p)
        owner = lambda place: self.dump[readback.HANGAR + place * readback.HANGAR_REC + SKELL_OWNER]
        known = sorted((s for s in parked if s[1] in presets), key=lambda s: owner(s[0]) == 0)      # Cross's last
        if len(known) < len(parked):
            self.left.append('%d Skells of frames without a preset' % (len(parked) - len(known)))
        if not known:
            self.left.append('the state has a Skell, which comes with the Skell License')
            return
        self.recipe['skells'] = [presets[frame] for _, frame, _ in known]
        fuel = Counter(int(f) if math.isfinite(f) and f > 0 else 0 for _, _, f in known).most_common(1)[0][0]
        tank = min(Grants(self.g.t, {}).skell_max(p) for p in self.recipe['skells'])
        self.recipe['fuel'] = str(min(fuel, tank))
        self.left.append('the %d Skells have the parts and names of their presets, and all the same fuel, %d%s' % (
            len(known), min(fuel, tank), ': the smallest tank of them holds no more' if fuel > tank else ''))

    def skell_parts(self, box):
        """Counter {(type, id): how many} of what the recipe's Skells put into the item box: the game adds a copy of
        each part of a preset. Weapons are given the type they have in `box`."""
        rows, out = self.g.t.by_id('DEF_DlList', [*SKELL_ARMOR, *SKELL_WEAPONS]), Counter()
        presets = self.recipe.get('skells') or [int(x.split()[1]) for x in self.state.grants if x.startswith('skell ')]
        for r in map(rows.get, presets):
            out.update((10 + n, r[c]) for n, c in enumerate(SKELL_ARMOR) if r[c])
            out.update((next((t for t in SKELL_WEAPON_TYPES if box[t, r[c]]), 18), r[c]) for c in SKELL_WEAPONS if r[c])
        return out

    def gear_and_items(self):
        """The item box, and who wears what. Gear the state puts on a recruit by itself is not named again."""
        g, r, lost = Grants(self.g.t, {}), self.recipe, Counter()
        has = laid_over(self.state, bytes(readback.SIZE))
        box, own = readback.items(self.dump), readback.items(has)
        for line in self.state.grants:
            word, *v = line.split()
            if word == 'item':
                own[int(v[0]), int(v[1])] += int(v[2])
        own += self.skell_parts(box)
        wears, dressed, named = readback.worn(self.dump), readback.worn(has), []
        kinds = {**dict.fromkeys(range(1, 6), 'armor'), 6: 'weapon', 7: 'weapon', **dict.fromkeys(
            range(10, 15), 'skell-armor'), 18: 'skell-weapon'}

        def piece(typ, i):
            """The kind of a piece --gear takes, else None."""
            kind = kinds.get(typ)
            return kind if kind and i in g.rows(TABLES[kind]) and g.gear_type(kind, i) == typ else None
        covered = {(who, ty) for (who, _), (typ, i, _) in wears.items() if typ < 6 and piece(typ, i)
                   for ty in shopgear.covers(g.rows(TABLES['armor'])[i]) - {typ}}
        for (who, place), (typ, i, _) in sorted(wears.items()):
            if who and who not in self.roster or dressed.get((who, place), (0, 0))[:2] == (typ, i):
                continue
            if PLACE_TYPE[place] != typ or not piece(typ, i) or (who, typ) in covered:
                lost['worn'] += 1
                continue
            named.append('%s:%s:%d' % (MEMBER_NAMES[who] if who else 'cross', piece(typ, i), i))
            own[typ, i] += 1
        empty = sum(at not in wears for at in dressed)
        if empty:
            self.left.append('%d places are empty in the save, where a recruit wears what they joined with' % empty)
        items, keys, probes = [], [], []
        for (typ, i), n in sorted(box.items()):
            more = n - own[typ, i]
            if typ in readback.AUGMENT_TYPES or typ == readback.WIDE:
                lost['augments' if typ != readback.WIDE else 'type 30'] += n
            elif typ not in readback.STACKS:
                if more > 0 and piece(typ, i):
                    named += ['bag:%s:%d' % (piece(typ, i), i)] * more
                elif more > 0:
                    lost['gear'] += more
            elif i not in g.rows(TABLES[typ]):
                lost['unknown'] += 1
            elif more > 0:
                if n > readback.STACK_MAX:
                    lost['full'] += 1
                more = min(more, readback.STACK_MAX)
                text = '%d' % i if more == 1 else '%dx%d' % (i, more)
                (keys if typ == KEY_ITEM else probes if typ == PROBE_ITEM else items).append(
                    text if typ in (KEY_ITEM, PROBE_ITEM) else '%s:%s' % (KIND_NAMES[typ], text))
        for key, value in (('items', items), ('key_items', keys), ('probes', probes), ('gear', named)):
            if value:
                r[key] = value
        pieces = len(readback.gear(self.dump))
        if pieces:
            self.left.append('traits changed, augments fitted and upgrades of the %d pieces of gear' % pieces)
        given = {i for typ, i in own if typ == TYPE_65}
        has = {i for i in range(1, readback.TYPE65_IDS + 1) if readback.has_type65(self.dump, i)}
        rest = len(has - given) - NEW_GAME_65
        if rest > 0:
            self.left.append('%d items of type 65' % rest)
        surplus = sum(n > box[k] for k, n in own.items() if k[0] != TYPE_65) + len(given - has)
        if surplus:
            self.left.append('%d kinds of item the state has more of than the save' % surplus)
        for key, text in (('augments', '%d augments'), ('type 30', '%d items of type 30'),
                          ('gear', '%d pieces of gear with no kind for --gear'),
                          ('worn', '%d pieces worn that --gear does not take there'),
                          ('unknown', '%d kinds of item the game\'s tables do not have'),
                          ('full', '%d stacks past the {} a stack holds'.format(readback.STACK_MAX))):
            if lost[key]:
                self.left.append(text % lost[key])

    def leftovers(self):
        """Hold the recipe's state against the save."""
        s, st = self.save, self.state
        value = lambda key: s.value(*key)
        made = {**st.flags, STORY: st.story}
        had = {(bits, i): v for bits in state_log.WIDTH_BASE for i, v in s.nonzero(bits)}
        wrong = {k: v for k, v in made.items() if value(k) != v}
        self.counts = {'save': len(had), 'given': sum(made.get(k) == v for k, v in had.items()),
                       'written': len(made), 'other': len(wrong), 'not_in_save': sum(k not in had for k in wrong)}
        self.wrong = {'flag:%d:%d' % k: (value(k), v) for k, v in sorted(wrong.items())}
        self.lacks = {'flag:%d:%d' % k: v for k, v in sorted(had.items()) if k not in made}
        self.wrong.update(self.fields())
        if self.story < STARTED:
            return
        if st.story != self.story and not self.stands:
            self.stands = 'the save is at story %d, and the recipe stands at %d' % (self.story, st.story)
        if self.stands:
            self.left.insert(0, self.stands)
        found = [p['flg'] for p in places.places(self.g.t) if s.value(1, p['flg'])]
        boxes = [i for i in self.g.t.by_id(world.BOXES) if i and s.value(1, BOX_OPENED + i)]
        for what, flags in (('places found', found), ('treasure boxes opened', [BOX_OPENED + i for i in boxes])):
            missing = sum(not st.flags.get((1, f)) for f in flags)
            if missing:
                self.left.append('%d of the %d %s, which no mission leads to' % (missing, len(flags), what))
        alive = {row for f, row in self.beaten.items() if st.flags.get((2, f)) != world.CLEARED}
        if alive:
            self.left.append('tyrants beaten at sites without a probe, where a state can\'t have them: enemy rows %s' %
                             numbers(sorted(alive)))
        at = self.reward_bytes()
        rewards = sum(bin(new & ~old).count('1') for line, (old, new) in self.wrong.items() if line.startswith('data:')
                      and int(line.split(':')[1], 16) in at)
        if rewards:
            self.left.append('survey rewards claimed in the state, and not in the save: %d' % rewards)
        for mid in self.open:
            step = next((x['_id'] for x in self.g.steps.get(mid, ()) if self.step_or_mission(x['_id']) == 1), None)
            here = [(2, self.state_index(row)) for row in (mid, step) if row]
            here += [(8, o['counter']) for o in (self.ms.objectives(step) if step else ()) if o.get('counter')]
            if str(mid) == self.recipe.get('mission') or all(st.flags.get(k, 0) == value(k) for k in here):
                continue        # the state has it at that step and with those kills too, by itself or by the recipe
            self.left.append('mission %d in progress%s: %s' % (
                mid, ' at step row %d' % step if step else '',
                "the generator can't have it here: %s" % self.refused[mid] if mid in self.refused else
                'a recipe has room for one, and --mission %d asks for this one%s' % (
                    mid, ', before the point of the chapter' if self.at else '')))
        more = [mid for mid in st.done if mid not in self.finished and self.g.q[mid][MISSION_INDEX]]
        if more:
            self.left.append('the state has missions finished that the save has not, as others ask for them: %s' %
                             numbers(more))

    def reward_bytes(self):
        """Where the survey rewards claimed are, a bit each."""
        return {REWARD_CLAIMED + (r['flag_index'] >> 3) for r in self.g.t.rows('SEG_ExploreReward', ['flag_index'])}

    def fields(self):
        """{line: (the save's value, the state's)} of the fields outside the flags that the state has otherwise: all of
        them, or those a log has."""
        known = bytearray(readback.SIZE)
        for at, body in self.save.records.items():
            known[at:at + len(body)] = body
        known = bytes(known[:readback.SIZE])
        made, out = laid_over(self.state, known), {}
        for line in self.state.lines():
            kind, v = compare.parse_state(line) or (None, ())
            if line.startswith('data:') and kind in ('set', 'fill'):
                off, width = v[:2]
                old, new = (int.from_bytes(d[off:off + width], 'little') for d in (known, made))
                if old != new and self.save.field(off, '%ds' % width):
                    out['data:%x:u%d' % (off, 8 * width)] = old, new
        return out

    def summary(self):
        """The description as text."""
        s, c = self.save, self.counts
        out = ["the state gives %d%% of the save's flag values (%d of %d), and %d%% of the %d it writes are the "
               "save's" % (
                   share(c['given'], c['save']), c['given'], c['save'], share(c['written'] - c['other'], c['written']),
                   c['written']),
               'save: story %d%s%s' % (self.story, ', the game cleared' if self.cleared else '', stood(s.live)),
               'recipe: %s, %d missions finished%s' % (
                   'at %s' % self.at['name'] if self.at else 'after chapter %s' % self.recipe['after'],
                   len(self.recipe.get('missions', ())),
                   ', mission %s in progress at step row %s' % (self.recipe['mission'], self.recipe['step'][1:])
                   if 'mission' in self.recipe else '')]
        out += ['note: %s' % n for n in s.notes]
        out += ['left out: %s' % x for x in self.left]
        if self.wrong:
            out.append('the state has otherwise: %s' % numbers(
                ['%s %d, not %d' % (k, new, old) for k, (old, new) in self.wrong.items()], 8))
        if self.wrong or self.lacks:
            out.append('--report lists every value that differs')
        return '\n'.join(out)

    def report(self):
        return {'story': self.story, 'cleared': self.cleared, 'live': self.save.live, 'notes': self.save.notes,
                'finished': self.finished, 'in_progress': self.under_way, 'flags': self.counts, 'left_out': self.left,
                'different': {k: {'save': old, 'state': new} for k, (old, new) in self.wrong.items()},
                'only_in_save': self.lacks}


def share(part, whole):
    return 100 * part // max(1, whole)


def stood(live):
    """Where and when a save was made, as text."""
    if not live:
        return ''
    return ', made%s at %s, at %02d:%02d' % (' on map %s' % live['map'] if 'map' in live else '', ','.join(
        '%g' % x for x in live['pos']), live['minutes'] // 60 % 24, live['minutes'] % 60)


def numbers(values, most=20):
    """The first of a list of numbers, as text."""
    return ', '.join(map(str, values[:most])) + (' and %d more' % (len(values) - most) if len(values) > most else '')


def laid_over(st, base):
    """The bytes a base save has once a state's lines are written over it, without its grants."""
    d = bytearray(base)
    for line in st.lines():
        kind, v = compare.parse_state(line) or (None, ())
        if kind == 'set':
            off, width, mask, value = v
            old = int.from_bytes(d[off:off + width], 'little')
            d[off:off + width] = (old & ~mask | value).to_bytes(width, 'little')
        elif kind == 'fill':
            off, width, value = v
            if compare.is_empty(int.from_bytes(d[off:off + width], 'little'), width):
                d[off:off + width] = value.to_bytes(width, 'little')
    return bytes(d)


def text_of(recipe):
    """A recipe file: a key per line."""
    return '{\n' + ',\n'.join('  %s: %s' % (json.dumps(k), json.dumps(v)) for k, v in recipe.items()) + '\n}\n'


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--game', required=True, help='game folder (reads romfs/romfs.bin)')
    ap.add_argument('save', help='a game data dump (gamedata-*.bin), an xcx.log, a bug report zip or a crash.txt')
    ap.add_argument('--when', default='last', help='the moment in a log: last (default), crash, or t=<seconds>')
    ap.add_argument('--mission', help='the mission in progress the recipe has, by id or name, or none (default: the '
                    'one taken last; none at a point inside a chapter)')
    ap.add_argument('--name', default='described', help="the recipe's name")
    ap.add_argument('--out', help='the recipe file (default: print it)')
    ap.add_argument('--report', help='JSON report: what was read, and what the recipe leaves out')
    a = ap.parse_args(argv)
    for option, path in (('--out', a.out), ('--report', a.report)):
        if path and (Path(path).is_dir() or not Path(path).resolve().parent.is_dir()):
            fail('%s: not a file in a folder that exists' % option)
    romfs = Path(a.game) / 'romfs'
    files = [Path(p).resolve() for p in (a.save, a.out, a.report, romfs / 'romfs.bin', romfs / 'index.json') if p]
    if len(set(files)) < len(files):
        fail("the save, --out, --report and the game's files are different files")
    save, dump = read(a.save, a.when)
    game = savegen.Game(savegen.Tables(a.game, None))
    d = Description(game, a.game, save, dump, a.mission, a.name)
    for option, path, text in (('--report', a.report, json.dumps(d.report(), indent=1) + '\n'),
                               ('--out', a.out, text_of(d.recipe))):
        try:
            if path:
                savegen.write_out(path, text)
        except OSError as e:
            fail('cannot write the file of %s, which can be incomplete now: %s' % (option, e.strerror))
    print(d.summary(), file=sys.stdout if a.out else sys.stderr)
    if not a.out:
        print(text_of(d.recipe), end='')


if __name__ == '__main__':
    main()
