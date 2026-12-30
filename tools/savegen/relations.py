"""What the talks of the missions and the story of a state have left (savegen.py state): that they have played, the
people met in them (PERSON), and the links of the Affinity Chart, one 4-bit value per pair of people
(npc_relatelist.flagname), 0 not shown, 1 to 7 which of the pair's texts is shown.

Read from the player's own scripts; nothing is listed here. The scripts write a link with
evt_status.set(value, pair, RELATE | RELATE_TO | RELATE_HIDE). All three end in the same store (main+0x2e99bc), so the
last write wins. So it does for what is known of a person: a 0 clears it when that person turns out to be somebody
else. A talk's mark is a flag of its own, at the talk's place among those the game has. A talk or scene counts when the
state could not have come about without it:
- accept: the talk that starts a mission (evt_quest.play);
- step: the talk that ends a step (QUEST_COMP1 its first exit, QUEST_COMP2 its second), by the exit the route takes; one
  talk per objective, or one for all of them when the step needs only one (rules.ANY);
- event: a script the mission plays by itself, when a step ends (PLAYS) or from an event point (FLD_EventPopList), but
  no event point that waits for the step the mission is at: the player may still have to get there;
- talk: a mission's talk (qev) that the talk tables (TALK) list for a step of the route, or for the mission while it is
  offered;
- story: a scene of the story the state has behind it (learn.Story).

They are replayed in order: a mission when the story reaches what its offer asks for, after the missions it needs, or
after the one whose talk hands it out (first of all when nothing tells); its steps along the route. A script branches,
and only the ways through it whose checks come out right at that moment count. Three things no script tells. When a
talk's answers write different values, the highest is taken. A 1, the text a link starts with, does not replace a later
one: it would only when missions were done in an unusual order. Both were compared with real saves and are right more
often than the other way round. And when several events can end the same objective, the first by name plays; another one
of its script whose checks hold only later plays too, when the player comes back to the step.

Left out: what people say when nothing asks for it (the tev scripts), and the people met only that way. A mission done
does not tell whether the player heard it.
"""
import functools
import itertools
import math
import re

import points
import rules
import sbv2dis
from gameconst import CHAPTER_ROWS, NEXT_B, STEP_INDEX

WRITES = ('RELATE', 'RELATE_TO', 'RELATE_HIDE')
PLAYS = ('9A72F23E', '0CC3C642')     # FLD_questlist: the script played when a step ends by its first, second exit
# the talk tables, one per place: script, kind of check (QUEST_CHECK: a mission or step), its row, lowest, highest state
TALK = ('051E98F3', '6D1D731F', '98768BE1', 'D7F1DC75', 'BF6CEA56')
QUEST_CHECK = 3
OFFERED, BEGIN = -2, -1              # places in a mission before its first step, 0
PEOPLE = ('46F70DBF', '9C057C2E')    # npc_relatelist: the pair's npc_union rows
# the named settings about a person: (width, first flag), a flag is that + the person's npc_union row. 0 clears one, as
# when a person turns out to be somebody else
PERSON = {'NPC_NAME': (1, 1), 'NPC_FACE': (1, 2050), 'NPC_JOB': (8, 3551), 'NPC_CHARA': (8, 1502)}
UNION_NAME = '539B57F0'              # npc_union: 'uni' + the number the settings know the person by
TALK_SEEN = 37399                    # 1-bit: a mission talk has played, + its place among the talks the game has
MAX_PATHS = 4000                     # ways through one function or event; the game has up to 1088
MAX_PAGES = 40000                    # pages followed on them


# ---- reading a script -------------------------------------------------------------------------------------------

class Script:
    """One .sb script, decoded far enough to follow every way through a function."""

    def __init__(self, data):
        sb = sbv2dis.SB(data)
        ids, strs, ints = sb.names(1), sb.names(4), sb.u32s(2)
        funcs = sb.entries(5, '<HHHHHHII')      # name id, -, arguments, locals, locals entry, -, start, end
        natives = ['%s.%s' % (ids[m], ids[f]) for m, f in sb.entries(6, '<HH')]
        at, (off, _, size) = sb.head(0)
        code = data[at + off:at + off + size]
        self.code = {ids[f[0]]: (f[6], min(f[7] + 1, len(code))) for f in funcs}      # function: from, to
        self.locals = {ids[f[0]]: self._locals(sb, f[3], f[4]) for f in funcs}
        self.read = lambda pc: self._op(code, pc, strs, ints, natives)

    @staticmethod
    def _op(code, pc, strs, ints, natives):
        """(operation, operand, next pc), the forms of one operation under one name. Unlike sbv2dis.listing, which
        prints them for reading, numbers have their sign here: they are compared."""
        name = sbv2dis.OPS[code[pc]]
        n = sbv2dis.SIZE[name]
        raw, nxt = code[pc + 1:pc + 1 + n], pc + 1 + n
        arg = int.from_bytes(raw, 'big')
        if name in ('JMP', 'JPF'):
            return name, pc + int.from_bytes(raw, 'big', signed=True), nxt
        if name == 'SWITCH':
            def word(k):
                return int.from_bytes(code[pc + 2 + 4 * k:pc + 6 + 4 * k], 'big', signed=True)
            return name, (pc + word(0), {word(1 + 2 * k): pc + word(2 + 2 * k) for k in range(arg)}), nxt + 4 + 8 * arg
        if name.startswith('POOL_STR'):
            return 'CONST', strs[arg], nxt
        if name.startswith('POOL_INT'):
            return 'CONST', (ints[arg] ^ 1 << 31) - (1 << 31), nxt
        if name.startswith('CONST_I'):
            return 'CONST', int.from_bytes(raw, 'big', signed=True), nxt
        if name.startswith('CONST_'):
            return 'CONST', int(name[6:]), nxt
        if name in ('LD_TRUE', 'LD_FALSE'):
            return 'CONST', name == 'LD_TRUE', nxt
        if name.startswith('PLUGIN'):
            return 'PLUGIN', natives[arg], nxt
        if name[:3] in ('LD_', 'ST_') and name[3:].isdigit():
            return name[:2], int(name[3:]), nxt
        return name, arg, nxt

    @staticmethod
    def _locals(sb, count, entry):
        """The numbers a function's locals start with: an entry is {offset of the pairs, their number}, a pair (type,
        value)."""
        if not count or entry == 0xFFFF:
            return [0] * count
        at, (off, _, size) = sb.head(10, 2, 4)

        def number(o, n=4):
            return int.from_bytes(sb.d[o:o + n], 'little', signed=n == 4)
        entry = at + off + number(at + off + size * entry, size)
        if number(entry + 4) != count:
            raise ValueError('a function has %d locals and values for %d' % (count, number(entry + 4)))
        return [number(entry + number(entry) + 8 * k + 4) for k in range(number(entry + 4))]

    def paths(self, name):
        """Every way through a function: [(calls, branches, returned value)]. calls: [(native, or '' for the script's
        own function, args)], first pushed first. branches: [(what was tested, outcome)]. What a native returns is
        ('call', n), n the place of its call; what is not known is None. What no script of the game has is a ValueError:
        following it further could go wrong unseen, or never end."""
        ops, (at, end) = {}, self.code[name]
        while at < end:
            ops[at] = self.read(at)
            at = ops[at][2]
        out, todo = [], [(self.code[name][0], [], list(self.locals[name]), [], [], {})]
        ways = 0
        while todo:
            ways += 1
            if ways > MAX_PATHS:
                raise ValueError('more than %d ways through %s' % (MAX_PATHS, name))
            pc, stack, loc, calls, tests, back = todo.pop()

            def looped(to):
                """Count a jump back; whether it is the third: twice round shows what a loop does."""
                nonlocal back
                back = {**back, pc: back.get(pc, 0) + 1} if to <= pc else back
                return back.get(pc, 0) > 2
            while True:
                if pc not in ops:
                    raise ValueError('%s goes on outside its code' % name)
                op, arg, pc_next = ops[pc]
                if op == 'CONST':
                    stack.append(arg)
                elif op == 'LD':
                    stack.append(loc[arg])
                elif op == 'ST':
                    loc[arg] = stack.pop()
                elif op in ('PLUGIN', 'CALL', 'CALL_W'):
                    n = stack.pop()                          # results << 8 | arguments
                    first = len(stack) - (n & 255) if isinstance(n, int) else -1
                    if first < 0:
                        raise ValueError('a call in %s without its arguments' % name)
                    calls.append((arg if op == 'PLUGIN' else '', stack[first:]))
                    stack[first:] = [('call', len(calls) - 1)] * (n >> 8)
                elif op == 'JMP':
                    pc_next = arg
                elif op == 'JPF':
                    v = stack.pop()
                    if isinstance(v, int):
                        pc_next = pc_next if v else arg
                    elif arg <= pc:
                        raise ValueError('%s goes back on a check' % name)
                    else:
                        todo.append((arg, [*stack], [*loc], [*calls], [*tests, (v, False)], back))
                        tests.append((v, True))
                elif op == 'SWITCH':
                    v, (other, cases) = stack.pop(), arg
                    if min([other, *cases.values()]) <= pc:
                        raise ValueError('%s goes back on a choice' % name)
                    if isinstance(v, int):
                        pc_next = cases.get(v, other)
                    else:
                        todo += [(to, [*stack], [*loc], [*calls], [*tests], back) for to in cases.values()]
                        pc_next = other
                elif op in ('RET', 'EXIT'):
                    out.append((calls, tests, stack.pop() if stack else None))
                    break
                elif op in ('POOL_FIXED', 'LD_NIL'):         # a number with a fraction, nothing: not compared here
                    stack.append(None)
                elif op in ('EQ', 'LT', 'LE', 'ADD', 'SUB'):
                    stack.pop()
                    stack[-1] = None
                else:
                    raise ValueError('%s in %s' % (op, name))
                if looped(pc_next):
                    break
                pc = pc_next
        return out


def _written(args, low=None, high=None):
    """The [name, id, value] a call of evt_status.set or evt_cond.state is about; its arguments are the other way
    round."""
    if [type(x) for x in args] != [int, int, str] or low is not None and not low <= args[0] <= high:
        raise ValueError('a setting with the arguments %r' % (args,))
    return args[::-1]


def _said(calls, tests):
    """What a way through a function checks and does, in order, or None when it can't be taken: ['if', any, [[kind, id,
    value], ...], holds] (any: one part is enough, else all are needed), [name, id, value] of a write the rules use, and
    ['PLAY', mission, 0] for a mission it starts."""
    out = []
    for what, holds in tests:
        if not what or what[0] != 'call' or calls[what[1]][0] != 'evt_cond.result':
            continue                                         # a choice, or something the rules do not use
        group, either = [], False
        for native, args in reversed(calls[:what[1]]):
            if native == 'evt_cond.begin':
                either = args[-1:] == [1]
                break
            if native == 'evt_cond.state':
                group.insert(0, _written(args))
        if group:
            out.append((what[1], ['if', either, group, holds]))
        elif not holds:
            return None                                      # a check with nothing in it always holds
    for k, (native, args) in enumerate(calls):
        if native == 'evt_quest.play':
            out.append((k, _written([0, *args, 'PLAY'])))
        elif native == 'evt_status.set' and args[-1:] and args[-1] in WRITES:
            out.append((k, _written(args, 0, 15)))
        elif native == 'evt_status.set' and args[-1:] and args[-1] in PERSON:
            out.append((k, _written(args, 0, (1 << PERSON[args[-1]][0]) - 1)))
        elif native == 'evt_status.set' and str(args[-1:]).startswith("['QUEST_COMP"):
            out.append((k, _written(args)))
    return [x for _, x in sorted(out, key=lambda x: x[0])]


def script_events(data):
    """The events of a talk or scene script: [(number, triggers, paths)]. A trigger is the list of
    checks checkEventID makes before it picks the event (any one trigger is enough; [[]]: always), a path what _said
    gives. An event goes from its first page to the page that one returns, and so on."""
    sc, triggers, out = Script(data), {}, []
    for calls, tests, ret in sc.paths('checkEventID') if 'checkEventID' in sc.code else ():
        checks = _said(calls, tests)
        if checks is not None:
            triggers.setdefault(ret, []).append([x for x in checks if x[0] == 'if'])
    for name in sc.code:
        if not (name[:5] == 'event' and name[5:].isdigit()):
            continue
        n, pages, done = int(name[5:]), {}, {}
        todo = [((sc.locals[name] or [1])[0] or 1, [], ())]
        followed = 0
        while todo:
            page, path, seen = todo.pop()
            followed += 1
            if len(done) > MAX_PATHS or followed > MAX_PAGES:
                raise ValueError('more than %d ways through %s' % (MAX_PATHS, name))
            if page not in pages:
                fn, found = 'event%d_%d_exec' % (n, page), {}
                for calls, tests, ret in sc.paths(fn) if fn in sc.code else ():
                    said = _said(calls, tests)
                    if not isinstance(ret, (int, type(None))):
                        raise ValueError('%s goes on with page %r' % (fn, ret))
                    if said is not None:
                        found[repr((said, ret))] = said, ret
                pages[page] = [*found.values()]
            if page in seen or not pages[page]:
                done[repr(path)] = path
            for said, then in pages[page] if page not in seen else ():
                if then:
                    todo.append((then, path + said, (*seen, page)))
                else:
                    done[repr(path + said)] = path + said
        out.append((n, triggers.get(n) or [[]], [done[k] for k in sorted(done)]))
    return out


@functools.cache
def talk_files():
    """{file hash: talk} of every mission talk's name: four digits of the mission's number, two of the talk's."""
    names = ('qev%06d' % n for n in range(310000))       # the last the game has is of 3002
    return {points.xxh64(('/script/jp/%s.sb' % n).encode()): n for n in names}


def read_events(ms, scenes):
    """{script: script_events()} of the game's mission talks, in order, and of these story scenes."""
    talks = sorted(n for h, n in talk_files().items() if h in ms.archive.files)
    return {n: points.read_script(ms, n, script_events) or [] for n in (*talks, *scenes)}


# ---- the rules --------------------------------------------------------------------------------------------------

class Links:
    """The rules for one game folder and these story scenes. `events` (tests) stands in for what read_events finds.

    A moment is a tuple that sorts: (story value, depth, mission, place in it), with a further number for what happens
    between two places. depth counts the missions a mission needs at the same story value; a scene has -1."""

    def __init__(self, ms, scenes=(), events=None):
        self.ms, self.g, self.q = ms, ms.g, ms.g.q
        self.flag = {r['_id']: r['flagname'] for r in self.g.t.rows('npc_relatelist', ['flagname']) if r['flagname']}
        self.plays, self.offers, self.asks = {}, {}, {}
        self._tables()
        self._order = {}
        self.person = {}             # {the number the settings know a person by: npc_union row}
        for r in self.g.t.rows('npc_union', [UNION_NAME]):
            if re.fullmatch(r'uni\d+', str(r[UNION_NAME])):
                self.person.setdefault(int(r[UNION_NAME][3:]), r['_id'])
        self.events = []
        self.given = {}              # {mission: [the missions one way through a talk that starts it is about]}
        found = read_events(ms, scenes) if events is None else events
        self.seen = {n: TALK_SEEN + i for i, n in enumerate(sorted(n for n in found if n[:2] != 'xs'))}
        for script, evs in sorted(found.items()):
            for n, triggers, paths in evs:
                for p in paths:
                    about = {(x[0], self._mission(x[1])) for x in p if x[0] not in ('if', *WRITES, *PERSON)}
                    for what, mid in about:
                        if what == 'PLAY':
                            self.given.setdefault(mid, []).append({m for _, m in about} - {None})
                self.events.append((script, n, *([[self._ready(x) for x in p] for p in some]
                                                 for some in (triggers, paths))))

    def _tables(self):
        """plays: {script: [(the condition it plays under, the step that plays it as it ends, or None)]}; offers:
        {mission: the conditions it is offered at}; asks: {script: the steps, or missions on offer, it is the talk of}.
        A condition is a list of parts (_condition)."""
        for table in ('FLD_EventPopList', 'FLD_BladeGuidePopList'):
            for r in self.g.t.rows(table, ['gameCondId', 'name']):
                parts = self._condition(r['gameCondId'])
                for p in parts:      # open only while mission m is not started: there m is offered
                    if p and p[0] == 'quest' and p[3] == 0 and not self.q[p[1]]['prt_quest_id']:
                        self.offers.setdefault(p[1], []).append(parts)
                if r['name']:
                    self.plays.setdefault(str(r['name']).lower(), []).append((parts, None))
        for _, rows in self.g.t.raw.values():
            for script, kind, i, lo, hi in ((r[c] for c in TALK) for r in rows if all(c in rows[0] for c in TALK)):
                if kind == QUEST_CHECK and i in self.q and str(script)[:3] == 'qev' and hi and (
                        lo == hi == 1 if self.q[i]['prt_quest_id'] else lo == 0):
                    self.asks.setdefault(script, set()).add(i)
        columns = self.g.t.by_id('FLD_questlist', PLAYS)
        for i, r in self.q.items():
            for col, value in zip(PLAYS, (2, 3)):
                if columns[i].get(col):
                    script = columns[i][col].replace('.sb', '').lower()
                    self.plays.setdefault(script, []).append(([('quest', i, value, 3)], i))
            if r['GameCondition'] and not r['prt_quest_id']:
                self.offers.setdefault(i, []).append(self._condition(r['GameCondition']))

    def _condition(self, gid):
        """A FLD_GameCondition row as parts that must all hold: ('quest', row, lowest, highest state), ('story', 0,
        lowest, highest), or None for one the rules know nothing about."""
        out = []
        for ty, sub in self.g.parts(gid):
            if ty == 1 and isinstance(sub, dict):
                out.append(('story', 0, sub['S_FLG_MIN'], sub['S_FLG_MAX'] or math.inf))
            elif ty == 2 and isinstance(sub, dict):
                out += [('quest', *slot) for slot in self.g.quest_slots(sub)]
            else:
                out.append(None)
        return out

    def _ready(self, x):
        """A step of a path with its check's parts as _condition has them: ['if', any, [parts, ...], holds]."""
        if x[0] != 'if':
            return x
        parts = {'QUEST': lambda i, v: [('quest', i, v, v)], 'QUEST(<=)': lambda i, v: [('quest', i, v, 3)],
                 'SCENARIO': lambda i, v: [('story', 0, i, i)],
                 'SCENARIO(<=)': lambda i, v: [('story', 0, i, math.inf)],
                 'RELATE': lambda i, v: [('link', i, v, v)], 'CONDITION': lambda i, v: self._condition(i)}
        return ['if', x[1], [parts.get(kind, lambda i, v: [None])(i, v) for kind, i, v in x[2]], x[3]]

    # when things happened

    def order(self, mid, inside=()):
        """(story value, depth, mission): when a mission is taken. The story value is the lowest its offer asks for.
        One without an offer that tells comes after the mission whose talk hands it out, by that one's offer; (0, 0)
        when that tells nothing either."""
        if mid in self._order and mid not in inside:
            return self._order[mid]
        found = self._offered(mid, inside)
        for others in self.given.get(mid, ()) if not found and mid not in inside else ():
            at = [min(x) for x in (self._offered(m, (*inside, mid)) for m in sorted(others)) if x]
            if at:
                found.append((max(at)[0], max(at)[1] + 1))
        out = (*min(found, default=(0, 0)), mid)
        if not inside:
            self._order[mid] = out
        return out

    def _offered(self, mid, inside):
        """[(story value, depth)] a mission's own offers tell."""
        key = next((k for k, row in CHAPTER_ROWS.items() if row == mid), None)
        found = [(self.g.chapter_end[key], 0)] if key else []
        if not key and mid not in inside:
            own = {mid, *(r['_id'] for r in self.g.steps.get(mid, ()))}
            offers = [ps for ps in self.offers.get(mid, ()) if not any(p and p[1] in own and p[2] for p in ps)]
            found = self._opens(mid, offers, inside) or self._opens(
                mid, map(self._condition, self.ms.offer(mid)), inside)      # when its giver is there
        return found

    def _opens(self, mid, offers, inside):
        """[(story value, depth)] of the offers that tell when they open."""
        found = []
        for parts in offers:
            story = max((p[2] for p in parts if p and p[0] == 'story'), default=0)
            needs = {self._mission(p[1]) for p in parts if p and p[0] == 'quest' and p[2]} - {None, mid}
            at = [self.order(m, (*inside, mid)) for m in sorted(needs)]
            if story or at:
                found.append(max([(story, 0), *((s, depth + 1) for s, depth, _ in at)]))
        return found

    def _mission(self, row):
        return self.q[row]['prt_quest_id'] or row if row in self.q else None

    def _times(self, walked):
        """{row: (from, to, value)} of the missions and steps: 0 up to and at `from`, under way (1) up to and at `to`,
        then `value`. walked: {mission: (its steps passed, [(row, value)], its state)}."""
        out = {}
        for mid, (steps, state) in walked.items():
            place = self.order(mid)
            begin = last = (*place, BEGIN)
            for k, (row, v) in enumerate(steps):
                out[row] = last, (*place, k), v
                last = *place, k
            out[mid] = begin, last, state
            if state < 2 and self._next(steps, mid):
                out[self._next(steps, mid)] = last, (math.inf,), 1
        return out

    def _next(self, steps, mid):
        """The step row after these."""
        row, v = steps[-1] if steps else (mid, 2)
        return self.q[row]['next_quest_a'] if v == 2 else self.q[row].get(NEXT_B)

    # one way through a script at a moment

    def _run(self, path, when, until, times, links):
        """{pair, or (setting, person): value} a path writes when it runs at a moment, or None when one of its checks
        can't come out as it did there. The story stands between when[0] and `until`; times: what _times gives; links:
        {pair: value} so far. A check sees what the path did before it, and one that is not known rules nothing out."""
        now, wrote = {}, {}                                  # rows of missions and steps, pairs

        def state(row):
            if row in now:
                return now[row]
            start, end, value = times.get(row, ((math.inf,), (math.inf,), 0))
            return 0 if when <= start else 1 if when <= end else value

        def holds(parts):
            """Whether all of them hold; None: not known."""
            known = True
            for p in parts:
                if p and p[0] == 'story':
                    if until < p[2] or p[3] < when[0]:
                        return False
                    known = known if p[2] <= when[0] and until <= p[3] else None
                elif p:
                    v = wrote.get(p[1], links.get(p[1], 0)) if p[0] == 'link' else state(p[1])
                    if not p[2] <= v <= p[3]:
                        return False
                else:
                    known = None
            return known
        for x in path:
            what, i, v = x[:3]
            if what == 'if':
                got = {holds(parts) for parts in x[2]}
                settles = i                                  # any: one that holds; all: one that does not
                if settles in got:
                    outcome = settles
                elif None in got:
                    continue
                else:
                    outcome = not settles
                if outcome != x[3]:
                    return None
            elif what in WRITES:
                if i in self.flag:
                    wrote[i] = v
            elif what in PERSON:
                if i in self.person:
                    wrote[what, i] = v
            elif i in times:
                start, end, value = times[i]
                now[i] = 1 if what == 'PLAY' else value
                for row, (since, to, last) in times.items():         # what begins or ends with it
                    if row != i and what != 'PLAY' and to == end:
                        now[row] = last
                    elif row != i and since == (start if what == 'PLAY' else end):
                        now[row] = 1
        return wrote

    def fired(self, walked, story, scenes=()):
        """The talks and scenes that have played: ([(when, kind, script, event, what _run gives)], in order, {pair, or
        (setting, person): value} after all of them). walked: {mission: ([(step row passed, 2 or 3)], the mission's
        state)}; scenes: [(moment, scene)] of the story."""
        times, plan, moment = self._times(walked), [], {n: t for t, n in scenes}
        for script, n, triggers, paths in self.events:
            did = {(x[0], x[1]) for p in paths for x in p if x[0] not in ('if', *WRITES, *PERSON)}
            ends = sorted((k, i) for k, i in did if k != 'PLAY' and i in self.q)
            takes = sorted(i for k, i in did if k == 'PLAY' and i in times)

            def could(when, links=None, until=story):
                return any(self._run(t, when, until, times, links or {}) is not None for t in triggers)

            def add(when, kind, some, until=story, ended=None):
                # do its checks hold then (0), only by now (1), or never (2)?
                rank = next((k for k, t in enumerate((when, (story, math.inf))) if could(t)), 2) if ended else 0
                plan.append((when, kind, rank, script, n, until, triggers, some, ended))
            if script[:2] == 'xs':
                if script in moment:
                    add(moment[script], 'story', paths, moment[script][0])
                continue
            # a talk that takes the mission whose step it ends is its opening talk only if it could run then
            if takes and all(could(times[m][0]) or m not in {self._mission(i) for _, i in ends} for m in takes):
                played = set()
                for m in sorted(takes, key=lambda m: times[m][0]):
                    ways = [p for p in paths if ['PLAY', m, 0] in p]
                    if not any(['PLAY', x, 0] in p for p in ways for x in played):       # else it took both at once
                        add(times[m][0], 'accept', ways)
                        played.add(m)
            elif ends:
                for k, row in ends:
                    r, (_, end, value) = self.q[row], times.get(row, (0, 0, 0))
                    one = not (r['next_quest_a'] and r.get(NEXT_B))        # a step with one exit: by that one
                    task = self.ms.rules.objectives(row)[0]
                    if value >= 2 and (one or value == int(k[10:]) + 1):
                        add(end, 'step', [p for p in paths if any(x[:2] == [k, row] for x in p)],
                            ended=(row, None if task and task.get(rules.ANY) == 1 else k))
            elif script in self.plays:
                when = self._first_play(script, triggers, story, times)
                if when:
                    add(when, 'event', paths)
            for i in sorted(self.asks.get(script, ())):
                if i in times and (self.q[i]['prt_quest_id'] == 0 or times[i][2] >= 2):
                    start = times[i][0]
                    add((*start, 0) if self.q[i]['prt_quest_id'] else (*start[:3], OFFERED), 'talk', paths)
        out, links, had = [], {}, {x[3:5] for x in plan if x[1] != 'talk'}
        by = {}                                              # what a step asked for: {rank: the event that ended it}
        for when, kind, rank, script, n, until, triggers, paths, ended in sorted(plan, key=lambda x: x[:5]):
            if kind == 'talk' and ((script, n) in had or not any(
                    self._run(t, when, until, times, links) is not None for t in triggers)):
                continue                                     # a talk counts once
            ways, vals = [self._run(p, when, until, times, links) for p in paths], {}
            if ended and any(way is not None for way in ways):
                claims = by.setdefault(ended, {})
                again = rank == 1 and claims.get(0, (script,))[0] == script      # the same talk, on a later visit
                if claims.setdefault(rank, (script, n)) != (script, n) or len(claims) > 1 and not again:
                    continue                                 # another one ended it
            for way in ways:
                for i, v in (way or {}).items():
                    vals[i] = max(v, vals.get(i, 0))
            if any(way is not None for way in ways):
                had.add((script, n))
                out.append((when, kind, script, n, vals))
                links.update({i: v for i, v in vals.items() if v != 1 or not links.get(i) or isinstance(i, tuple)})
        return out, links

    def _first_play(self, script, triggers, story, times):
        """The first moment a mission plays a script of self.plays by itself, or None."""
        found = []
        # without the steps (and missions) just begun: what waits for one of those may still be to come
        past = {i: t for i, t in times.items() if t[2] >= 2 or t[1] not in (t[0], (math.inf,))}
        for parts, ends in self.plays[script]:
            for t in triggers:
                asked = [p for p in (*parts, *(p for x in t for some in x[2] for p in some)) if p]
                needed = [*parts, *(p for x in t if x[3] for some in x[2] for p in some)]
                if not any(p and p[0] == 'quest' and p[2] >= 1 for p in needed):
                    continue                                 # no mission has to be under way or done for it
                # what it asks for can only change when a mission or step begins or ends, or the story moves
                at = {m for p in asked if p[0] == 'quest' and p[1] in times for m in times[p[1]][:2]}
                at |= {(p[2],) for p in asked if p[0] == 'story'}
                if ends is not None:                         # it plays then or never
                    at = {times[ends][1]} if ends in times else set()
                check = [['if', False, [parts], True], *t]
                views = (times, past) if ends is None else (times,)
                found += [(*m, 1) for m in at if m[0] <= story and all(
                    self._run(check, (*m, 1), m[0], known, {}) is not None for known in views)]
        return min(found, default=None)


# ---- in a state -------------------------------------------------------------------------------------------------

def walked(st):
    """{mission: ([(step row passed, 2 or 3)], its state)} of the missions a State has finished or under way."""
    mr, out = rules.MissionRules(st.g), {}
    for mid in dict.fromkeys([*st.done, *st.accept]):
        choices = st.mission['choices'] if st.mission and st.mission['id'] == mid else st.routes.get(mid, '')
        steps, end = mr.route(mid, choices)
        if mid not in st.done:
            steps, end = [*itertools.takewhile(lambda s: st.flags.get((2, st.g.q[s[0]][STEP_INDEX]), 0) >= 2, steps)], 1
        out[mid] = steps, end
    return out


def moments(story, played):
    """[(moment, scene)] of [(chapter key, scenes)]: each at the story value it leaves."""
    out = []
    for key, names in played:
        c = story.chapter(key)
        value = c.first
        for i, n in enumerate(names):
            value = max(value, *c.scenes[n]['sets'], 0)
            out.append(((value, -1, 0, i), n))
    return out


def apply(st, links=True):
    """Write what the talks leave into a State: that they have played, the people met in them, and (`links`) the links
    of the Affinity Chart with the names of the people they join. The grant lines the scenes' own settings of these got
    (learn.py) go: the game makes those after it has loaded the state, and would set back what a mission moved on."""
    story = st.story_rules
    rules_ = Links(story.ms, [n for _, names in st.scenes for n in names])
    fired, found = rules_.fired(walked(st), st.story, moments(story, st.scenes))
    people = {i: v for i, v in found.items() if isinstance(i, tuple)}
    chart = {i: v for i, v in found.items() if links and i not in people}

    def decided(line):
        name, *i = line.split()[1:3]
        return name in WRITES and int(i[0]) in chart or name in PERSON and (name, int(i[0])) in people
    before = len(st.grants)
    st.grants = [x for x in st.grants if not decided(x)]
    for i, v in chart.items():
        if v:
            st.flags[4, rules_.flag[i]] = v
        else:
            st.flags.setdefault((4, rules_.flag[i]), 0)      # hidden again, unless --links asks for it
    for r in st.g.t.rows('npc_relatelist', ['flagname']):
        if st.flags.get((4, r['flagname'])):
            st.flags.update({(1, PERSON['NPC_NAME'][1] + r[c]): 1 for c in PEOPLE if r[c]})
    for (name, i), v in people.items():
        width, first = PERSON[name]
        st.flags[width, first + rules_.person[i]] = v
    talks = {script for _, _, script, _, _ in fired if script in rules_.seen}
    st.flags.update({(1, rules_.seen[n]): 1 for n in talks})
    st.notes.append('the talks (tools/savegen/relations.py): %d mission talks played, %d people known from talks and '
                    'scenes, %d links shown on the Affinity Chart; %d of the named settings of the story scenes are in '
                    'these instead of the grant file' % (
                        len(talks), sum(v for (name, _), v in people.items() if name == 'NPC_NAME'),
                        sum(map(bool, chart.values())), before - len(st.grants)))
