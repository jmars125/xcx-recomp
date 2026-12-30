"""Enemies by name: level, hours, weather and spawn points (`savegen.py enemies`; docs/save-generator.md, "Enemies").

Everything is read at run time from the player's own game files; none of it is stored here.
- CHR_EnList has a row per enemy kind. Rows are counted from 0 here, as the placement files count them.
- gimmick/<map>/arrangement_enemypopdata.gimk places them: after a 16-byte `SPT ` header a `GIMK` section of 56-byte
  spawn points (a position in three floats at +8, the number of its group at +52) and a `GMEP` section of 152-byte
  groups, each starting with up to three pairs of an enemy row and how likely it is.
- CHR_EnPopParam says when: the hours from and to (0 and 0: all day) and a mask of the weather it comes out in.
"""
import re
import struct

from didyoumean import fail, is_number, unknown
from gameconst import ZONES
from missions import CLOSE, DAMAGED, score, text_table, words
from world import TYRANT_CLEARS

NAMES = '23786F1B'                              # the enemy name table of common_ms.bdat
TYRANT = 'CDAC5776'                             # CHR_EnList
HOURS, WEATHER = ('E389552F', '9559F2C0'), '9710913A'       # CHR_EnPopParam
ANY_WEATHER = 0x0FFFFFFF
# The maps with placed enemies. Squad missions are played on a copy of the continent, one up, with enemies of its own.
CONTINENT_MAPS = {1501: ZONES[2], 1601: ZONES[4], 1701: ZONES[5], 2001: ZONES[6], 2201: ZONES[7]}
SQUAD_MAPS = {m + 1: name + ' in squad missions' for m, name in CONTINENT_MAPS.items()}
MAPS = {1001: 'New LA', **CONTINENT_MAPS, **SQUAD_MAPS,
        **{m: 'map %d' % m for m in (4000, 6000, 7000, 8000, 9000, 10000)}}
WARP_ZONES = (6000, 7000)       # the plan line `warp` takes these with the map in front
NO_WARP = {4000, 8000, 9000, 10000, *SQUAD_MAPS}        # and only reaches the maps of the open world besides
HEADER, POINT, GROUP = 16, 56, 152


def placed(data):
    """{enemy row: {(x, y, z): whether other enemies can stand there}} of a placement file."""
    count, size = struct.unpack_from('<HI', data, HEADER + 6)
    groups = 2 * HEADER + size
    n, = struct.unpack_from('<H', data, HEADER + size + 6)
    if (data[:4], data[HEADER:HEADER + 4], data[HEADER + size:HEADER + size + 4]) != (b'SPT ', b'GIMK', b'GMEP') or (
            size != HEADER + POINT * count):
        raise ValueError('not a placement file')
    out = {}
    for i in range(count):
        at = 2 * HEADER + POINT * i
        group, = struct.unpack_from('<I', data, at + 52)
        if group >= n:
            raise ValueError('spawn point %d has no group' % i)
        slots = struct.unpack_from('<6I', data, groups + GROUP * group)
        rows = {row for row, chance in zip(slots[::2], slots[1::2]) if row and chance}     # row 0: nobody
        for row in rows:
            out.setdefault(row, {})[struct.unpack_from('<3f', data, at + 8)] = len(rows) > 1
    return out


class Enemies:
    def __init__(self, tables, game_dir, lang=None):
        self.archive = tables.archive
        self.rows = tables.rows('CHR_EnList', ['Name', 'LvMin', 'LvMax', 'PopParamID'])
        self.when = tables.by_id('CHR_EnPopParam')
        self.names = text_table(self.archive, game_dir, lang, NAMES, 'enemy')
        segments = tables.rows('SEG_NormalList', ['evt_clear_type', 'evt_clear_value1'])
        self.surveyed = {s['evt_clear_value1'] for s in segments if s['evt_clear_type'] == TYRANT_CLEARS}
        self.spawns = {}        # row -> [(map, position, whether other enemies can stand there)]
        for m in MAPS:
            path = 'gimmick/%d/arrangement_enemypopdata.gimk' % m
            if not self.archive.has(path):
                continue
            try:
                for row, points in placed(self.archive.read(path)).items():
                    self.spawns.setdefault(row, []).extend((m, at, shared) for at, shared in points.items())
            except DAMAGED as e:
                fail('%s in the game files is damaged: %s' % (path, e))

    def name(self, row):
        # some names carry the game's text tags
        return re.sub(r'\[[^\]]*\]', '', self.names.get(self.rows[row]['Name']) or '').strip()

    def find(self, query, tyrants=False):
        """The rows a number or a typed name means: those on the ordinary maps first, then the best fit."""
        if is_number(query):
            if int(query) >= len(self.rows):
                fail('enemy row %s: 0 to %d' % (query, len(self.rows) - 1))
            return [int(query)]
        kinds = {}              # name -> its rows
        for i, r in enumerate(self.rows):
            name = self.name(i) if r[TYRANT] or not tyrants else ''
            if name:
                kinds.setdefault(name, []).append(i)
        fits, typed = {name: score(query, name) for name in kinds}, set(words(query))
        best = max(fits.values(), default=0)
        if best <= CLOSE:
            unknown('tyrant' if tyrants else 'enemy', query, sorted(kinds))
        found = [n for n in kinds if typed <= set(words(n))] or [       # every word of it, else what comes close
            n for n, fit in fits.items() if fit >= best - 0.15]
        return sorted((i for n in found for i in kinds[n]), key=lambda i: (self.met(i), -fits[self.name(i)], i))

    def met(self, row):
        """0: placed on an ordinary map, 1: only in squad missions, 2: nowhere."""
        return min((int(m in SQUAD_MAPS) for m, *_ in self.spawns.get(row, ())), default=2)

    def about(self, row):
        """One line: the row, its name, level and when it is out."""
        r = self.rows[row]
        when = self.when.get(r['PopParamID'], {})
        start, end = (when.get(c, 0) for c in HOURS)
        tyrant = ' (tyrant, on the survey map)' if row in self.surveyed else ' (tyrant)' if r[TYRANT] else ''
        return '%-5d %s%s, level %s, %s%s' % (
            row, self.name(row) or '(no name)', tyrant,
            r['LvMin'] if r['LvMin'] == r['LvMax'] else '%d-%d' % (r['LvMin'], r['LvMax']),
            '%02d:00 to %02d:00' % (start, end) if start or end else 'all day',
            '' if when.get(WEATHER, ANY_WEATHER) == ANY_WEATHER else ', only in some weather')

    def places(self, row):
        """A line per spawn point: position, map, and whether something else can stand there instead."""
        return ['      %s%.1f,%.1f,%.1f  %s%s%s' % ('%d:' % m if m in WARP_ZONES else '', *at, MAPS[m],
                                                    ', not by warp' if m in NO_WARP else '',
                                                    ' (or another enemy)' if shared else '')
                for m, at, shared in self.spawns.get(row, ())]


def listing(en, query, tyrants=False, every=False, shown=12, points=3):
    """The text of `savegen.py enemies`: a line per kind and its first spawn points, or every point of a single kind.
    every: more kinds than `shown` too."""
    found = en.find(query, tyrants)
    shown = len(found) if every else shown
    lines = []
    for row in found[:shown]:
        places = en.places(row)
        first = places if len(found) == 1 else places[:points]
        lines += [en.about(row), *first]
        if len(first) < len(places):
            lines.append('      and %d more: savegen.py enemies %d' % (len(places) - len(first), row))
        if not places:
            lines.append('      no spawn point in the placement files; a story scene or an event may bring it')
    if len(found) > shown:
        lines.append('%d more kinds; use more of the name, --tyrants or --all' % (len(found) - shown))
    return '\n'.join(lines)
