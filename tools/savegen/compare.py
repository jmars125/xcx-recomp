"""Checks a made save against the state it was asked for: the XCX_DEV_STATE file (and its XCX_DEV_GRANT file) it was
made from, against the game data dump of that save loaded again without them (runtime/save_meta.c, XCX_SAVE_META=1).

    python tools/savegen/compare.py --asked ch08.txt --dump gamedata-world-<time>-<n>.bin

--grants names the grant file; without it, <asked>.grant.txt is taken when it is there, as savegen.py writes it.

A line per value that did not hold, `mismatch <asked line>: <what the save has>`, with -v also
`unchecked <line>: <why>`.
The last line is `compare: <held> of <checked> held, <n> mismatches, <u> unchecked`. Exit 0: every checked value held;
1: a mismatch; 2: nothing can be checked, or a file can't be used, and then the last line says why.

The files are read as the game reads them (runtime/dev_state.c, runtime/dev_grant.c): `#` starts a comment, and a line
the game would leave out is a mismatch. This reader is stricter with a state line's number: no sign, no blank and
nothing past 32 bits; and it doesn't know flag:0:, which the game takes for the accepted list. What the lines are
checked for:
- scenario=, flag:, data:<offset>:<type>= and |=: the bytes all of them leave, written in their order, so of two lines
  for the same value the last one counts, as for every line below. A character's EXP may be up to FOUND_EXP higher:
  finding a place on the way to the save gives some.
- data:<offset>:<type>?=: the field has that value or one of the save's own, as the game fills it only where the save
  has nothing (0 or, read as signed, negative). What the base save had there isn't in the dump, so where another line
  writes the same bytes this one isn't checked, and neither is one before it.
- accept=, unaccept=: the mission is in the accepted list, or is not. After accepted=clear also that the list starts
  with the accept= missions in their order; without it, a mission the base save had keeps its place.
- item: at least that many in the box. Type 65: the item is had.
- equip: that piece is worn in that place, and it is a piece of the box.
- skell: at least as many Skells in the hangar as there are such lines.
- flight: the flag. fuel <amount>: every Skell has that much, or up to REFUELED more: one that nobody rides fills up
  slowly.
Not checked: data:zero (the game fills the range again) and what it wipes of the lines before it, accepted=clear itself,
fuel full, status, event, ride, chaptertitle, and items of a type readback.py has no list for. For the grants, the log
of the run that made the save says whether they were done.
"""
import argparse
import re
import struct
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import readback  # noqa: E402
import state_log  # noqa: E402  (readback puts tools/ on the path)
from gameconst import CHAR_EXP, CHAR_NAME_BASE, CHAR_SIZE, FLIGHT_FLAG  # noqa: E402
from grants import EQUIP_SLOT  # noqa: E402
from savegen import DEV_GRANT_MAX, DEV_STATE_MAX  # noqa: E402

WIDTH = {'u8': 1, 'u16': 2, 'u32': 4}
# a number as each parser takes it: decimal or 0x hex; in C_NUMBER (strtoul with base 0) a leading 0 is octal and
# nothing is 0
NUMBER, C_NUMBER = '(0[xX][0-9a-fA-F]+|[0-9]+)', '(0[xX][0-9a-fA-F]+|0[0-7]*|[1-9][0-9]*|)'
HEX = '((?:0[xX])?[0-9a-fA-F]+)'
STATE_LINES = {
    'scenario': re.compile('scenario=%s' % C_NUMBER),
    'flag': re.compile('flag:%s:%s=%s' % ((C_NUMBER,) * 3)),
    'zero': re.compile('data:zero:%s:%s' % (HEX, HEX)),
    'data': re.compile(r'data:%s:(u8|u16|u32)([|?]?)=%s' % (HEX, NUMBER)),
    'accept': re.compile('accept=%s' % C_NUMBER),
    'unaccept': re.compile('unaccept=%s' % C_NUMBER),
    'clear': re.compile('accepted=clear'),
}
# a grant word -> its numbers: how few, then for each the lowest and highest
GRANT_LINES = {
    'item': (2, (0, 0xFF), (1, 0xFFFF), (1, 999)),
    'equip': (3, (0, readback.CHARACTERS - 1), (min(EQUIP_SLOT), max(EQUIP_SLOT)), (1, 0x1FFF)),
    'skell': (1, (1, 0xFFFF), (0, readback.CHARACTERS - 1), (0, 1), (0, 1)),
    'flight': (0,),
    'ride': (1, (1, 0xFFFF), (1, 0xFF)),
    'status': (2, (0, 0xFFFFFFFF), (0, 0xFFFFFFFF)),
    'chaptertitle': (1, (1000, 1999), (0, 36000)),
}
MAY_RISE = {CHAR_NAME_BASE + k * CHAR_SIZE + CHAR_EXP for k in range(readback.CHARACTERS)}
FOUND_EXP = 100                 # 0 or 10 was seen in the game; what an old save had is thousands
REFUELED = 100                  # 8 in 40 s were seen in the game; a full tank, as a new Skell has it, is thousands more
GRANT_LINE = 512                # characters of a grant line, with the end
NOT_A_LINE = 'not a line the game is known to take'
TOO_MANY = 'the game leaves this line out: it takes %d'
IN_THE_LOG = 'the log of the run that made the save says whether it was done'


def lines_of(text):
    """The lines that say something, without comments and the blanks around them."""
    return [s for s in (line.split('#')[0].strip(' \t\r') for line in text.split('\n')) if s]


def number(text, octal=False):
    if text[:2] in ('0x', '0X'):
        return int(text, 16)
    if octal and text[:1] == '0':
        return int(text, 8)
    return int(text.lstrip('0')[:20] or 0)              # 20 digits are past every limit, and int() takes only so many


class Result:
    def __init__(self):
        self.rows = []              # (held, mismatch or unchecked; line; detail)

    def judge(self, line, ok, detail):
        self.rows.append(('held' if ok else 'mismatch', line, detail))

    def skip(self, line, why):
        self.rows.append(('unchecked', line, why))

    def count(self, kind):
        return sum(k == kind for k, _, _ in self.rows)


def parse_state(line):
    """(kind, numbers) of a state line, or None when the game would leave it out. What sets a value comes as
    ('set', (offset, bytes, mask, value)), what only fills an empty field as ('fill', (offset, bytes, value))."""
    for kind, pattern in STATE_LINES.items():
        m = pattern.fullmatch(line)
        if not m:
            continue
        g = m.groups()
        if kind == 'zero':
            off, n = int(g[0], 16), int(g[1], 16)
            return (kind, (off, n)) if n and off + n <= readback.SIZE else None
        if kind == 'data':
            off, width, value = int(g[0], 16), WIDTH[g[1]], number(g[3])
            if off % width or off + width > readback.SIZE or value >> 8 * width:
                return None
            if g[2] == '?':
                return 'fill', (off, width, value)
            return 'set', (off, width, value if g[2] else (1 << 8 * width) - 1, value)
        v = [number(x, octal=True) for x in g]
        if kind in ('scenario', 'flag'):
            bits, index, value = v if kind == 'flag' else (16, 1, *v)
            if bits not in state_log.WIDTH_BASE or value >> bits:
                return None
            off, shift = state_log.WIDTH_BASE[bits] + index * bits // 32 * 4, index * bits % 32
            if off >= state_log.WIDTH_END[bits]:
                return None
            return 'set', (readback.FLAGS + off, 4, (1 << bits) - 1 << shift, value << shift)
        return (kind, v) if kind == 'clear' or 0 < v[0] <= 0xFFFF else None
    return None


def is_empty(value, width):
    """Whether a `?=` line writes over this: 0 or, read as signed, negative (runtime/dev_state.c, fill)."""
    return not value or bool(value >> 8 * width - 1)


def compare_state(res, lines, d):
    """Judge the lines of a state file."""
    values, want = {}, bytearray(d)         # {(offset, bytes, mask): line}; the dump with every line's value put in
    accepts, gone, cleared = [], [], False
    fills, wrote = {}, []       # {(offset, bytes): (line, value)}; (offset, bytes, mask) of each line so far
    taken = 0
    for line in lines:
        kind, v = parse_state(line) or (None, ())
        taken += kind is not None
        if taken > DEV_STATE_MAX:
            res.judge(line, False, TOO_MANY % DEV_STATE_MAX)
        elif kind == 'fill':
            off, width, value = v
            if any(writes(x, off, width) for x in wrote):
                res.skip(line, 'an earlier line writes there too')
                for x in [x for x in values if writes(x, off, width)]:
                    res.skip(values.pop(x), 'a later line may write there too: %s' % line)
                drop_fills(res, fills, (off, width, None), line)
            else:
                fills[off, width] = line, value
            wrote.append((off, width, None))
        elif kind == 'set':
            off, width, mask, value = v
            drop_fills(res, fills, (off, width, mask), line)
            wrote.append((off, width, mask))
            old = int.from_bytes(want[off:off + width], 'little')
            want[off:off + width] = (old & ~mask | value).to_bytes(width, 'little')
            values[off, width, mask] = line
        elif kind == 'zero':
            res.skip(line, 'the game fills the range again')
            drop_fills(res, fills, (*v, None), line)
            wrote.append((*v, None))
            for off, width, mask in list(values):
                left = sum(mask & 0xFF << 8 * k for k in range(width) if not v[0] <= off + k < sum(v))
                if left != mask:
                    was = values.pop((off, width, mask))
                    if left:                        # judged by what the zeroes leave of it
                        values[off, width, left] = was
                    else:
                        res.skip(was, 'a later line zeroes it: %s' % line)
            if v[0] < state_log.ACCEPTED_COUNT + 4 and state_log.ACCEPTED < sum(v):
                for was, _ in accepts:
                    res.skip(was, 'a later line zeroes the list: %s' % line)
                accepts = []
        elif kind == 'clear':
            res.skip(line, 'the accept= lines say what the list holds')
            accepts, cleared = [], True
        elif kind == 'accept':
            gone = [x for x in gone if x[1] != v[0]]
            if v[0] not in [m for _, m in accepts]:
                accepts.append((line, v[0]))
        elif kind == 'unaccept':
            accepts = [x for x in accepts if x[1] != v[0]]
            gone = [x for x in gone if x[1] != v[0]]
            gone.append((line, v[0]))
        else:
            res.judge(line, False, NOT_A_LINE)
    for (off, width, mask), line in values.items():
        # a flag shows as its value, a field as the bytes it is
        shift = 0 if line.startswith('data:') else (mask & -mask).bit_length() - 1
        asked, got = ((int.from_bytes(x[off:off + width], 'little') & mask) >> shift for x in (want, d))
        if not mask:
            res.skip(line, 'it sets nothing')
        elif off in MAY_RISE and mask == 0xFFFFFFFF:
            most = asked + FOUND_EXP
            res.judge(line, asked <= got <= most, 'want %d to %d, got %d' % (asked, most, got))
        elif any(exp - width < off < exp + 4 for exp in MAY_RISE):
            res.skip(line, 'the EXP may have risen, and then its bits are others')
        else:
            res.judge(line, got == asked, 'want %d, got %d' % (asked, got))
    for (off, width), (line, value) in fills.items():
        got = int.from_bytes(d[off:off + width], 'little')
        if any(exp - width < off < exp + 4 for exp in MAY_RISE) and not (off in MAY_RISE and width == 4):
            res.skip(line, 'the EXP may have risen, and then its bits are others')
            continue
        res.judge(line, got == value or not is_empty(got, width), "want %d or the save's own, got %d" % (value, got))
    listed = readback.state(d).accepted()
    for n, (line, m) in enumerate(accepts):
        if m not in listed:
            res.judge(line, False, 'not in the accepted list')
        elif cleared:
            at = listed.index(m)
            res.judge(line, at == n, 'want place %d of the accepted list, got %d' % (n + 1, at + 1))
        else:
            res.judge(line, True, 'in the accepted list')
    for line, m in gone:
        res.judge(line, m not in listed, 'still in the accepted list' if m in listed else 'not in the accepted list')


def writes(what, off, n):
    """Whether (offset, bytes, mask or None for all of them) has a bit in the n bytes at off."""
    at, width, mask = what
    if mask is None:
        return at < off + n and off < at + width
    return any(mask >> 8 * k & 0xFF and off <= at + k < off + n for k in range(width))


def drop_fills(res, fills, what, line):
    """Take out the `?=` lines whose bytes a later line writes."""
    for at in [x for x in fills if writes(what, *x)]:
        res.skip(fills.pop(at)[0], 'a later line writes there too: %s' % line)


def parse_grant(line):
    """(word, numbers) of a grant line, or None when the game would leave it out. fuel <amount> comes as a float."""
    word, *rest = re.split('[ \t\r]+', line)
    if len(line) >= GRANT_LINE:
        return None
    if word == 'event':
        return (word, ()) if len(rest) == 1 and len(rest[0]) < 24 else None
    if word == 'fuel':
        if rest == ['full']:
            return 'fuel full', ()
        if len(rest) != 1 or not re.fullmatch(r'[0-9]+(\.[0-9]*)?', rest[0]):
            return None
        v = struct.unpack('<f', struct.pack('<f', min(float(rest[0]), 1e9)))        # a float32, as the game keeps it
        return (word, v) if v[0] < 1e9 else None
    if word == 'status' and not re.fullmatch('[A-Z0-9_]{1,23}', rest.pop(0) if rest else ''):
        return None
    if word not in GRANT_LINES or not all(re.fullmatch(NUMBER, x) for x in rest):
        return None
    least, *limits = GRANT_LINES[word]
    v = tuple(number(x) for x in rest)
    if not least <= len(v) <= len(limits) or any(not lo <= x <= hi for x, (lo, hi) in zip(v, limits)):
        return None
    return word, v


def compare_grants(res, lines, d):
    """Judge the lines of a grant file."""
    wanted, dressed, skells, fuel, taken = Counter(), {}, 0, None, 0
    for line in lines:
        word, v = parse_grant(line) or (None, ())
        taken += word is not None
        if word is None or taken > DEV_GRANT_MAX:
            res.judge(line, False, TOO_MANY % DEV_GRANT_MAX if word else NOT_A_LINE)
        elif word == 'item':
            wanted[v[:2]] += (*v, 1)[2]
        elif word == 'equip':
            dressed[v[0], EQUIP_SLOT[v[1]]] = line, v[1:]
        elif word == 'flight':
            res.judge(line, readback.state(d).value(1, FLIGHT_FLAG), 'the flag is not set')
        elif word == 'fuel':
            fuel = line, v[0]
        else:
            if word in ('skell', 'fuel full') and fuel:
                res.skip(fuel[0], 'a later line changes tanks: %s' % line)
                fuel = None
            if word == 'skell':
                skells += 1
            else:
                res.skip(line, IN_THE_LOG)
    box, worn, pieces, parked = readback.items(d), readback.worn(d), set(readback.gear(d)), readback.skells(d)
    for (typ, i), n in sorted(wanted.items()):
        line = 'item %d %d %d' % (typ, i, n)
        if typ == 65:
            res.judge(line, readback.has_type65(d, i), 'not had')
        elif typ in readback.STACKS or typ in readback.AUGMENT_TYPES or any(typ in t for _, t in readback.GEAR):
            over = typ in readback.STACKS and n > readback.STACK_MAX
            res.judge(line, box[typ, i] >= n, 'want at least %d, got %d%s' % (
                n, box[typ, i], ' (a stack holds %d)' % readback.STACK_MAX if over else ''))
        else:
            res.skip(line, 'where a save keeps items of type %d is not known' % typ)
    for at, (line, want) in dressed.items():
        typ, i, serial = worn.get(at, (0, 0, 0))
        if (typ, i) != want:
            res.judge(line, False, 'wears %s' % ('type %d, id %d' % (typ, i) if i else 'nothing there'))
        else:
            res.judge(line, (typ, i, serial) in pieces, 'the piece worn is not in the box')
    if skells:
        res.judge('skell x%d' % skells, len(parked) >= skells,
                  'want at least %d Skells, got %d' % (skells, len(parked)))
    if fuel:
        off = [f for _, _, f in parked if not -0.5 < f - fuel[1] <= REFUELED]
        res.judge(fuel[0], parked and not off, 'got %s' % (', '.join('%.0f' % f for f in off) or 'no Skell'))


def show(text):
    """Print a line whatever the output's code page has."""
    print(text.encode('ascii', 'backslashreplace').decode())


def compare(asked, grants, d):
    """The Result of a state file's text and a grant file's ('' for none) against a dump."""
    res = Result()
    compare_state(res, lines_of(asked), d)
    compare_grants(res, lines_of(grants), d)
    return res


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('--asked', required=True, help='the XCX_DEV_STATE file the save was made from')
    ap.add_argument('--grants', help='its XCX_DEV_GRANT file (default: <asked>.grant.txt when it is there)')
    ap.add_argument('--dump', required=True, help='the game data dump of the made save loaded again (gamedata-*.bin)')
    ap.add_argument('-v', action='store_true', help='list the unchecked lines too')
    a = ap.parse_args(argv)
    beside = Path(a.asked + '.grant.txt')
    grants = Path(a.grants) if a.grants is not None else beside if beside.is_file() else None
    try:
        # as the game reads them: only \n ends a line, any byte is taken, and a BOM spoils a state's first line
        asked = Path(a.asked).read_bytes().decode('utf-8', 'surrogateescape')
        given = grants.read_bytes().decode('utf-8-sig', 'surrogateescape') if grants else ''
        d = Path(a.dump).read_bytes()
    except OSError as e:
        show('compare: %s' % e)
        return 2
    if len(d) < readback.SIZE:
        show('compare: %s has %d bytes, not a whole game data dump (%d)' % (a.dump, len(d), readback.SIZE))
        return 2
    if not grants:
        print('compare: no grant file, so items, gear and Skells are not checked (--grants names one)')
    res = compare(asked, given, d)
    for kind, line, detail in res.rows:
        if kind == 'mismatch' or (kind == 'unchecked' and a.v):
            show('%s %s: %s' % (kind, line, detail))
    held, bad = res.count('held'), res.count('mismatch')
    print('compare: %d of %d held, %d mismatches, %d unchecked' % (held, held + bad, bad, res.count('unchecked')))
    return 1 if bad else 0 if held else 2


if __name__ == '__main__':
    sys.exit(main())
