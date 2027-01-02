"""Reads the game state that runtime/state_log.c writes into the log (docs/state-log.md) back out of a player's
xcx.log, a bug report zip or a crash.txt: the newest complete state-store snapshot (a full one) at or before a
point, with the state-change lines after it applied. A summary line without a snapshot is for reading by eye. No game files.

    python tools/state_log.py <xcx.log | bug-report.zip | crash.txt>          # the state, readable
    python tools/state_log.py <file> --at t=812.5                             # as of that time in the log's lines
    python tools/state_log.py <file> --at crash                               # as of the last line before a crash
    python tools/state_log.py <file> --json state.json                        # everything decoded, as JSON
    python tools/state_log.py <file> --store store.bin                        # the flag store's bytes (0x7800)
    python tools/state_log.py <file> --dev-state state.txt                    # an XCX_DEV_STATE file (dev_state.c)

A bug report zip is read for its logs/xcx.log, or for its crash.txt with --at crash (the zip's crash.txt is the
newest crash of any run, not necessarily of the run in the log) or when the log has no snapshot. A crash.txt is read
for its "Game state (state_log)" block, which is already as of the crash.

The --dev-state file holds the story's progress, the accepted missions and every mission state (2-bit value) that is
not 0. It only writes the values it is given and only adds to the accepted list (no accepted=clear line), so load a
save that is no further along than the reporter's (one with fewer missions taken or done) with XCX_DEV_STATE=<file>. Levels, funds and
the party are not written into the file; they are in the readable output and the JSON (a hand-written data: line of
dev_state.c can set such a field, docs/testing.md "Game state").
"""
import argparse
import io
import json
import re
import struct
import sys
import zipfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

MAGIC = b'XSL1'
LIVE_REC = 0xFFFFFFF0                       # the record that is not game data: live position, time of day, map
STORE_SIZE = 0x7800
# the store's arrays (runtime/flag_store.h FLAG_REGIONS): width in bits -> offset; each ends where the next begins
WIDTH_BASE = {1: 0x0, 2: 0x2000, 4: 0x2800, 8: 0x3800, 16: 0x5800, 32: 0x6800}
WIDTH_END = dict(zip(WIDTH_BASE, list(WIDTH_BASE.values())[1:] + [STORE_SIZE]))
STORY = (16, 1)                             # the story's progress (dev_state.c: getScenario)
FLIGHT = (1, 35344)                         # Skells can fly
CHARS, CHAR_BASE, CHAR_SIZE = 23, 0xF8, 0x7F8
ACCEPTED, ACCEPTED_COUNT = 0x95728, 0x97668
FUNDS, PARTY, DIVISION = 0x1B5CC, 0x1B5DC, 0x79ACC

# A zip of some KB can unpack to GB, and the file can be a stranger's
FILE_MAX = 512 << 20                        # bytes of a file in a zip (runtime/bug_report.c ZIP_FILE_LIMIT)
LINE_MAX = 4096                             # characters of a line (the game cuts its own at about 2000)
KEPT_MAX = 128 << 20                        # memory for the lines about the state
CHANGES_MAX = 200000                        # changes after one snapshot
PAYLOAD_MAX = 1 << 20                       # bytes of a snapshot (at most RAW_CAP of runtime/state_log.c, 64 KB)
KEPT = 'state-', 'state_log', 'FATAL:'      # what the lines that parse() looks at have in them

LINE_VERSION = 1                            # the state-store line's layout (parts of base62); XSL1 versions the payload
OTHER_RE = re.compile(r'state-store: v(\d+) ')
STORE_RE = re.compile(r'state-store: v1 (\d+) ([0-9a-f]{8}) (\d+)/(\d+) ([0-9A-Za-z]+) \(([^,()]+), t=([\d.]+)\)')
CHANGE_RE = re.compile(r'state-change: (t=[\d.]+(?: (?:t=[\d.]+|\d+:\d+ \d+>\d+))+)\s*$')
TOKEN_RE = re.compile(r't=([\d.]+)|(\d+):(\d+) (\d+)>(\d+)')
DIGIT = {c: i for i, c in enumerate('0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz')}


def changes_in(line):
    """[(t, bits, index, old, new)] of a state-change line (a t= before each look's changes, then 'bits:index a>b'),
    or [] for any other line."""
    m = CHANGE_RE.search(line)
    if not m:
        return []
    out, t = [], None
    for tm, b, i, a, c in TOKEN_RE.findall(m.group(1)):
        if tm:
            t = float(tm)
        else:
            out.append((t, int(b), int(i), int(a), int(c)))
    return out


def decode(text, n):
    """The n deflated bytes a state-store snapshot's base62 text holds (6 digits per little-endian u32, most
    significant first; the last word padded with zeros)."""
    if len(text) % 6:
        raise ValueError('base62 text is not whole groups')
    out = bytearray()
    for g in range(0, len(text), 6):
        v = 0
        for ch in text[g:g + 6]:
            v = v * 62 + DIGIT[ch]
        if v >= 1 << 32:
            raise ValueError('base62 group past 32 bits')
        out += v.to_bytes(4, 'little')
    return bytes(out[:n]) if 0 <= len(out) - n < 4 else bytes()


def dev_state_max():
    """dev_state.c's MAX_SETTINGS, worked out from the source (a sum of numbers and flag_store.h's names), so the two
    can't disagree; 512 when it can't be read."""
    try:
        src = (ROOT / 'runtime' / 'dev_state.c').read_text(encoding='utf-8')
        hdr = (ROOT / 'runtime' / 'flag_store.h').read_text(encoding='utf-8')
        expr = re.search(r'#define MAX_SETTINGS ([^/\n]+)', src).group(1).strip().strip('()')
        consts = {n: int(v, 0) for n, v in re.findall(r'#define (\w+) (0x[0-9A-Fa-f]+|\d+)u?\b', hdr)}
        return sum(consts[t] if t in consts else int(t.rstrip('u'), 0) for t in (x.strip() for x in expr.split('+')))
    except (OSError, AttributeError, KeyError, ValueError):
        return 512


class Refused(SystemExit):
    """A file that the game did not write. The message has nothing of the file in it, its name neither."""


LARGER = 'the log is larger than any the game writes'


def kept_lines(f):
    """The lines of an open file that parse() looks at, without the rest in memory. A line longer than any of the
    game's comes in pieces."""
    out, size = [], 0
    for line in iter(lambda: f.readline(LINE_MAX), ''):
        if ('state' in line or 'FATAL:' in line) and any(k in line for k in KEPT):     # the cheap test first
            out.append(line.rstrip('\n'))
            size += sys.getsizeof(line) + 8
            if size > KEPT_MAX:
                raise Refused(LARGER)
    return out


def read_inputs(path, at):
    """[(its lines about the game state, name)] to try in order: a log or a crash.txt alone; a bug report zip's
    logs/xcx.log then its crash.txt (crash.txt first with --at crash)."""
    path = Path(path)
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as z:
            names = z.namelist()
            order = ['crash.txt', 'logs/xcx.log'] if at == 'crash' else ['logs/xcx.log', 'crash.txt']
            out = []
            for n in order:
                if n not in names:
                    continue
                info = z.getinfo(n)
                if info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
                    raise Refused('the zip is packed in a way the game does not use')   # nor bounded in every Python
                if info.file_size > FILE_MAX:
                    raise Refused(LARGER)
                with z.open(n) as f:
                    out.append((kept_lines(io.TextIOWrapper(f, encoding='utf-8', errors='replace')),
                                '%s:%s' % (path.name, n)))
            if not out:
                raise SystemExit('%s: neither logs/xcx.log nor crash.txt in the zip' % path)
            return out
    with path.open(encoding='utf-8', errors='replace') as f:
        return [(kept_lines(f), path.name)]


class State:
    def __init__(self, store, records, live, why, t, changes):
        self.store = store          # bytearray(STORE_SIZE), the snapshot's store with the changes after it applied
        self.records = records      # {game data offset: bytes}
        self.live = live            # {'pos': [x, y, z], 'minutes': m, 'map': id} or {}
        self.why, self.t = why, t   # the snapshot's reason (load, save, bug report, timer) and its time
        self.changes = changes      # [(t, bits, index, old, new)] applied after the snapshot
        self.notes = []             # a crash block's notes: a load under way, changes lost

    def value(self, bits, index):
        per = 32 // bits
        o = WIDTH_BASE[bits] + (index // per) * 4
        if o + 4 > WIDTH_END[bits]:
            raise ValueError('%d:%d is past its array' % (bits, index))
        w = struct.unpack_from('<I', self.store, o)[0]
        return w if bits == 32 else (w >> ((index % per) * bits)) & ((1 << bits) - 1)

    def set(self, bits, index, value):
        per = 32 // bits
        o = WIDTH_BASE[bits] + (index // per) * 4
        if o + 4 > WIDTH_END[bits]:
            return
        w = struct.unpack_from('<I', self.store, o)[0]
        if bits == 32:
            w = value & 0xFFFFFFFF
        else:
            sh, m = (index % per) * bits, (1 << bits) - 1
            w = (w & ~(m << sh)) | ((value & m) << sh)
        struct.pack_into('<I', self.store, o, w)

    def nonzero(self, bits):
        """(index, value) of every value of this width that is not 0."""
        per, m = 32 // bits, (1 << bits) - 1
        out = []
        for o in range(WIDTH_BASE[bits], WIDTH_END[bits], 4):
            w = struct.unpack_from('<I', self.store, o)[0]
            if not w:
                continue
            first = (o - WIDTH_BASE[bits]) // 4 * per
            for j in range(per):
                v = w if bits == 32 else (w >> (j * bits)) & m
                if v:
                    out.append((first + j, v))
        return out

    def field(self, off, fmt):
        """A game data field from the records, or None when no record covers it."""
        n = struct.calcsize(fmt)
        for base, body in self.records.items():
            if base <= off and off + n <= base + len(body):
                return struct.unpack_from(fmt, body, off - base)
        return None

    def accepted(self):
        count = self.field(ACCEPTED_COUNT, '<I')
        body = self.records.get(ACCEPTED)
        if not count or not body:
            return []
        n = min(count[0], len(body) // 2)
        return list(struct.unpack_from('<%dH' % n, body, 0))

    def characters(self):
        """[(index, level, exp, class, rank)] of the character table's entries that have a level."""
        out = []
        for k in range(CHARS):
            lv = self.field(CHAR_BASE + k * CHAR_SIZE + 0x7A, '<HI')   # u16 level, u32 EXP
            cr = self.field(CHAR_BASE + k * CHAR_SIZE + 0x2F0, '<HHHH')
            if lv and lv[0]:
                out.append((k, lv[0], lv[1], cr[0] if cr else None, cr[2] if cr else None))
        return out

    def party(self):
        """pc ids of the party's members after Cross (a slot's id is 16 bits, 2 | pc_id << 8; what is above
        it can be anything in a player's save)."""
        out = []
        for i in range(1, 4):
            s = self.field(PARTY + 8 * i, '<I')
            if s and (s[0] & 0xFF) == 2:
                out.append(s[0] >> 8 & 0xFF)
        return out

    def to_json(self):
        funds = self.field(FUNDS, '<I')
        division = self.field(DIVISION, '<B')
        return {
            'snapshot': {'why': self.why, 't': self.t, 'changes_after': len(self.changes), 'notes': self.notes},
            'story': self.value(*STORY), 'flight': self.value(*FLIGHT),
            'live': self.live, 'funds': funds[0] if funds else None, 'division': division[0] if division else None,
            'party': self.party(),
            'characters': [{'index': k, 'level': lv, 'exp': exp, 'class': c, 'rank': r}
                           for k, lv, exp, c, r in self.characters()],
            'accepted': self.accepted(),
            'missions': {str(i): v for i, v in self.nonzero(2)},
            'flags': {str(b): {str(i): v for i, v in self.nonzero(b)} for b in (1, 4, 8, 16, 32)},
            'changes': [{'t': t, 'value': '%d:%d' % (b, i), 'from': a, 'to': c} for t, b, i, a, c in self.changes],
        }

    def dev_state(self):
        """An XCX_DEV_STATE file (runtime/dev_state.c): the story, the accepted missions, the mission states."""
        lines = ['# from %s, t=%.1f (%s), %d changes after it' % ('state_log', self.t, self.why, len(self.changes)),
                 'scenario=%d' % self.value(*STORY)]
        lines += ['accept=%d' % q for q in self.accepted()]
        lines += ['flag:2:%d=%d' % (i, v) for i, v in self.nonzero(2)]
        return lines


def parse(lines, at='last'):
    """The State at a point: 'last' (the end), 'crash' (an xcx.log up to its FATAL line), or 't=<seconds>' (the
    game's run time in the lines). The lines of a crash.txt are its state block, whatever the point: the log tail
    before it is older. SystemExit when no snapshot is readable."""
    block = next((i for i, l in enumerate(lines) if l.startswith('Game state (state_log)')), None)
    if block is not None:
        lines = lines[block:]
    end, limit = len(lines), None
    if at == 'crash':
        end = next((i for i, l in enumerate(lines) if 'FATAL:' in l), end)
    elif at.startswith('t='):
        limit = float(at[2:])
    elif at != 'last':
        raise SystemExit('--at: last, crash or t=<seconds>')
    snaps, parts = [], {}   # snaps: (line index, n, crc, base62 text, why, t); parts: (crc, n, total) -> {k: text}
    others = set()
    for i in range(end):
        m = STORE_RE.search(lines[i])
        if not m:
            v = OTHER_RE.search(lines[i])
            if v and int(v.group(1)) != LINE_VERSION:
                others.add('v' + v.group(1))
            continue
        n, crc, k, total = int(m.group(1)), m.group(2), int(m.group(3)), int(m.group(4))
        got = parts.setdefault((crc, n, total), {})
        got[k] = m.group(5)
        if len(got) < total:
            continue
        del parts[(crc, n, total)]
        t = float(m.group(7))
        if (limit is None or t <= limit) and all(j in got for j in range(1, total + 1)):
            snaps.append((i, n, crc, ''.join(got[j] for j in range(1, total + 1)), m.group(6), t))
    for snap_i, n, crc, text, why, t in reversed(snaps):   # the newest first; decoded only when it is the one read
        try:
            data = decode(text, n)
        except (KeyError, ValueError):
            continue
        if len(data) != n or zlib.crc32(data) != int(crc, 16):
            continue   # cut or edited: an older snapshot and the changes after it stand in
        try:
            packed = zlib.decompressobj(-15)
            raw = packed.decompress(data, PAYLOAD_MAX)
        except zlib.error:
            continue
        if not packed.eof:
            continue   # cut short, or larger than any snapshot
        if raw[:4] != MAGIC or len(raw) < 8:
            others.add('payload ' + raw[:4].decode('ascii', 'replace'))
            continue
        size = struct.unpack_from('<I', raw, 4)[0]
        store = bytearray(STORE_SIZE)
        store[:min(size, STORE_SIZE)] = raw[8:8 + min(size, STORE_SIZE)]
        records, live, o = {}, {}, 8 + size
        while o + 8 <= len(raw):
            off, ln = struct.unpack_from('<II', raw, o)
            body = raw[o + 8:o + 8 + ln]
            if off == LIVE_REC and ln >= 24:
                x, y, z, tod = struct.unpack_from('<4f', body, 0)
                live = {'pos': [round(x, 1), round(y, 1), round(z, 1)], 'minutes': int(tod),
                        'map': body[16:24].split(b'\0')[0].decode('ascii', 'replace')}
            else:
                records[off] = body
            o += 8 + ln
        st = State(store, records, live, why, t, [])
        if block is not None:   # state-loading: a load had begun; state-gap: changes the block could not keep
            st.notes = [l[l.index('state-'):] for l in lines[:end] if l.startswith(('state-loading:', 'state-gap:'))]
        for l in lines[snap_i + 1:end]:   # a later snapshot that failed: a load among them would not show
            if 'state-store: not written' in l:
                st.notes.append(l[l.index('state-store:'):])
        done = False
        for l in lines[snap_i + 1:end]:
            for ct, b, idx, old, new in changes_in(l):
                if limit is not None and ct > limit:
                    done = True
                    break
                if ct < t:
                    continue   # older than the snapshot (a crash block's look of the snapshot): in it already
                if b in WIDTH_BASE:
                    st.set(b, idx, new)
                    st.changes.append((ct, b, idx, old, new))
                    if len(st.changes) > CHANGES_MAX:
                        raise Refused(LARGER)
            if done:
                break
        return st
    if others:
        raise SystemExit('no state-store snapshot this tool reads%s: the log has %s (this tool reads %s, payload %s)'
                         % ('' if at == 'last' else ' before ' + at, ', '.join(sorted(others)),
                            'v%d' % LINE_VERSION, MAGIC.decode()))
    raise SystemExit('no readable state-store snapshot%s' % ('' if at == 'last' else ' before ' + at))


def readable(st, name):
    j = st.to_json()
    live = st.live or {}
    m = live.get('minutes', 0)
    out = ['%s: snapshot at t=%.1f (%s), %d changes after it' % (name, st.t, st.why, len(st.changes))]
    out += ['note: ' + n for n in st.notes]
    out.append('story %d, flight %d' % (j['story'], j['flight']))
    if live:
        out.append('map %s, pos %s, time %02d:%02d' % (live['map'] or '?', ' '.join('%.0f' % v for v in live['pos']),
                                                        m // 60 % 24, m % 60))
    out.append('funds %s, division %s, party %s' % (j['funds'], j['division'],
                                                    ','.join(map(str, j['party'])) or 'solo'))
    for c in j['characters']:
        out.append('  character %d: Lv %d (EXP %d), class %s rank %s' % (c['index'], c['level'], c['exp'],
                                                                         c['class'], c['rank']))
    out.append('accepted missions (%d): %s' % (len(j['accepted']), ' '.join(map(str, j['accepted']))))
    ms = st.nonzero(2)
    out.append('mission states not 0: %d (taken %d, done %d)' % (len(ms), sum(v == 1 for _, v in ms),
                                                                sum(v == 2 for _, v in ms)))
    return out


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split('\n\n')[0])
    ap.add_argument('file', help="xcx.log, a bug report zip or a crash.txt")
    ap.add_argument('--at', default=None, help='last (default), crash, or t=<seconds>')
    ap.add_argument('--json', help='write everything decoded here')
    ap.add_argument('--store', help="write the flag store's bytes here")
    ap.add_argument('--dev-state', help='write an XCX_DEV_STATE file here')
    a = ap.parse_args(argv)
    tries = read_inputs(a.file, a.at or 'last')
    for k, (lines, name) in enumerate(tries):
        try:
            st = parse(lines, a.at or 'last')
            break
        except SystemExit:
            if k == len(tries) - 1:
                raise
    print('\n'.join(readable(st, name)))
    if a.json:
        Path(a.json).write_text(json.dumps(st.to_json(), indent=1) + '\n', encoding='utf-8')
    if a.store:
        Path(a.store).write_bytes(bytes(st.store))
    if a.dev_state:
        lines = st.dev_state()
        settings = len(lines) - 1
        if settings > dev_state_max():
            raise SystemExit('--dev-state: %d settings, dev_state.c takes %d: not written' % (settings,
                                                                                            dev_state_max()))
        Path(a.dev_state).write_text('\n'.join(lines) + '\n', encoding='utf-8')
        print('dev state: %d settings in %s' % (settings, a.dev_state))
    return 0


if __name__ == '__main__':
    sys.exit(main())
