"""Reading a made save back and checking it against what was asked (tools/savegen/readback.py, compare.py): no game, no
game data.

    python tests/savegen_compare_test.py -v

FakeGame below takes the lines of a state and a grant file into a made-up game data object, at offsets written out here
rather than taken from the code under test. Every id and value is invented.
"""
import contextlib
import io
import re
import struct
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(HERE))
sys.path.insert(0, str(ROOT / 'tools' / 'savegen'))
import savegen_fixture as F  # noqa: E402
import compare  # noqa: E402
import gameconst as K  # noqa: E402
import grants  # noqa: E402
import readback  # noqa: E402
import savegen  # noqa: E402

SIZE, STORE = 0xB0000, 0x72E78
WIDTHS = {1: 0x0, 2: 0x2000, 4: 0x2800, 8: 0x3800, 16: 0x5800, 32: 0x6800}
LIST, COUNT = 0x95728, 0x97668
GEAR_AT = {1: 0x3A980, 2: 0x3A980, 3: 0x3A980, 4: 0x3A980, 5: 0x3A980, 6: 0x4A340, 7: 0x59D00,
           **{t: 0x1B600 for t in range(10, 15)}, **{t: 0x2AFC0 for t in range(15, 20)}}
STACK_AT = {26: 0x6D530, 28: 0x6FAB0, 27: 0x6FF60, 29: 0x70D70, 25: 0x72990, 30: 0x724E0, 31: 0x72BE8}
PLACE = {6: 0, 7: 1, 2: 2, 1: 3, 3: 4, 4: 5, 5: 6}
SEEN = 1 << 31
NO_GRANTS = 'compare: no grant file, so items, gear and Skells are not checked (--grants names one)'


class FakeGame:
    def __init__(self):
        self.d = bytearray(SIZE)
        self.serial = 0

    def u8(self, o, v):
        self.d[o] = v

    def u16(self, o, v):
        struct.pack_into('<H', self.d, o, v)

    def u32(self, o, v):
        struct.pack_into('<I', self.d, o, v)

    def get(self, o):
        return struct.unpack_from('<I', self.d, o)[0]

    def flag(self, bits, index, value):
        o, shift = STORE + WIDTHS[bits] + index * bits // 32 * 4, index * bits % 32
        self.u32(o, self.get(o) & ~(((1 << bits) - 1) << shift) & 0xFFFFFFFF | value << shift)

    def accept(self, *missions):
        for m in missions:
            n = self.get(COUNT)
            self.u16(LIST + 2 * n, m)
            self.u32(COUNT, n + 1)

    def piece(self, typ, i, marks=SEEN):
        o = GEAR_AT[typ]
        while self.get(o):
            o += 0x40
        self.serial += 1
        self.u32(o, i | typ << 13 | 1 << 19 | marks)
        self.u32(o + 8, self.serial)
        return o

    def stack(self, typ, i, n, marks=SEEN):
        o = STACK_AT[typ]
        while self.get(o):
            o += 24 if typ == 30 else 12
        self.u32(o, i | typ << 13 | n << 19 | marks)
        return o

    def slot(self, who, typ):
        return 0xB0 + who * 0x7F8 + 0xC8 + PLACE[typ] * 0x34

    def equip(self, who, typ, i, serial=None):
        self.u32(self.slot(who, typ), i | 0xABCD << 16)      # the half above the id is not part of it
        self.u32(self.slot(who, typ) + 4, (self.serial if serial is None else serial) << 6 | typ)

    def skell(self, frame=7, fuel=0.0):
        o = 0xC35C
        while self.d[o + 0xC]:
            o += 0x400
        self.d[o + 0xC] = ord('S')
        self.u16(o + 0x238, frame)
        struct.pack_into('<f', self.d, o + 0x3FC, fuel)
        return o

    def load(self, state, given=''):
        """What the game does with the lines savegen.py writes."""
        for line in state.splitlines():
            key, _, value = line.split('#')[0].partition('=')
            if key == 'scenario':
                self.flag(16, 1, int(value))
            elif key.startswith('flag:'):
                self.flag(*map(int, key[5:].split(':')), int(value))
            elif key == 'accept':
                self.accept(int(value))
            elif key.startswith('data:'):
                _, off, ty = key.split(':')
                o, n = int(off, 16), {'u8': 1, 'u16': 2, 'u32': 4}[ty.rstrip('|?')]
                old = int.from_bytes(self.d[o:o + n], 'little') if ty.endswith('|') else 0
                has = int.from_bytes(self.d[o:o + n], 'little', signed=True)
                if not ty.endswith('?') or has <= 0:
                    self.d[o:o + n] = (old | int(value)).to_bytes(n, 'little')
        for line in given.splitlines():
            word, *v = line.split('#')[0].split() or ['']
            if word == 'item':
                typ, i, n = map(int, v)
                for _ in range(n if typ in GEAR_AT else 1):
                    self.piece(typ, i) if typ in GEAR_AT else self.stack(typ, i, n)
            elif word == 'equip':
                self.equip(*map(int, v))
            elif word == 'skell':
                self.skell()
            elif word == 'fuel':
                for o in range(0xC35C, 0xC35C + 60 * 0x400, 0x400):
                    if self.d[o + 0xC]:
                        struct.pack_into('<f', self.d, o + 0x3FC, float(v[0]))
        return self


def rows(state='', given='', game=None):
    return compare.compare(state, given, (game or FakeGame()).d).rows


class LineTest(unittest.TestCase):
    """Each kind of line, on a save that has the value and on ones that do not."""

    def verdicts(self, state='', given='', game=None):
        return [(kind, line) for kind, line, _ in rows(state, given, game)]

    def check(self, line, held, *lost, given=False):
        """`line` holds in the save `held` and in none of `lost` (each a function on a FakeGame)."""
        for make, want in ((held, 'held'), *((x, 'mismatch') for x in lost)):
            game = FakeGame()
            make(game)
            got = self.verdicts(*(('', line) if given else (line, '')), game)
            self.assertEqual([k for k, _ in got], [want], (line, got))

    def test_story_and_flags(self):
        self.check('scenario=9050', lambda g: g.flag(16, 1, 9050), lambda g: g.flag(16, 1, 9051), lambda g: None)
        for bits, index, value in ((1, 65535, 1), (2, 40, 2), (4, 159, 7), (8, 3, 200), (16, 9, 60000),
                                   (32, 1023, 1 << 31)):
            line = 'flag:%d:%d=%d' % (bits, index, value)
            with self.subTest(line):
                self.check(line, lambda g: g.flag(bits, index, value), lambda g: g.flag(bits, index, value - 1),
                           lambda g: g.flag(bits, index - 1, value))
        self.check('flag:1:8=0', lambda g: g.flag(1, 9, 1), lambda g: g.flag(1, 8, 1))

    def test_numbers_as_the_game_reads_them(self):
        self.check('flag:0x2:0x28=0x2', lambda g: g.flag(2, 40, 2), lambda g: None)
        self.check(' \tscenario=7 \t\r', lambda g: g.flag(16, 1, 7), lambda g: None)
        self.check('  scenario=7 # the end of it', lambda g: g.flag(16, 1, 7), lambda g: None)
        self.check('data:1b5cc:u32=0x10', lambda g: g.u32(0x1B5CC, 16), lambda g: g.u32(0x1B5CC, 10))
        self.check('item 0x1a 0x2 0x3', lambda g: g.stack(26, 2, 3), lambda g: g.stack(26, 2, 2), given=True)
        self.check('item\t026  02 010', lambda g: g.stack(26, 2, 10), lambda g: g.stack(26, 2, 8), given=True)
        self.check('data:0x200:u8=010', lambda g: g.u16(0x200, 10), lambda g: g.u16(0x200, 8))
        self.check('scenario=010', lambda g: g.flag(16, 1, 8), lambda g: g.flag(16, 1, 10))
        self.check('flag:1:8=', lambda g: None, lambda g: g.flag(1, 8, 1))

    def test_fields(self):
        self.check('data:200:u8=5', lambda g: g.u32(0x200, 0xFF05), lambda g: g.u32(0x200, 0xFF06))
        self.check('data:202:u16=700', lambda g: g.u16(0x202, 700), lambda g: g.u16(0x202, 701))
        self.check('data:200:u8|=5', lambda g: g.u32(0x200, 7), lambda g: g.u32(0x200, 4), lambda g: None)

    def test_a_field_filled_where_the_save_has_nothing(self):
        self.check('data:200:u8?=5', lambda g: g.u8(0x200, 5), lambda g: None, lambda g: g.u8(0x200, 0xFE))
        self.check('data:200:u8?=5', lambda g: g.u8(0x200, 0x7F), lambda g: g.u8(0x200, 0x80))      # the save's own
        self.check('data:202:u16?=5', lambda g: g.u16(0x202, 0xFF), lambda g: g.u16(0x202, 0xFF00))
        self.check('data:200:u32?=5', lambda g: g.u32(0x200, 0xFFFF), lambda g: g.u32(0x200, 1 << 31))
        self.check('data:200:u8?=0xfe', lambda g: g.u8(0x200, 0xFE), lambda g: None)

    def test_a_filled_field_and_other_lines_for_it(self):
        """What the field had before the `?=` line can't be told then: it and the lines before it aren't judged."""
        fill, more, less = 'data:200:u8?=5', 'data:200:u8?=6', 'data:200:u8?=0xfe'
        for before in ('data:200:u8=0', 'data:200:u8|=1', 'data:200:u16=0', 'data:zero:200:4', more, less,
                       'data:200:u16?=128', 'data:200:u32=0'):
            with self.subTest(before):
                self.assertEqual({k for k, _ in self.verdicts(before + '\n' + fill)}, {'unchecked'})
        self.assertEqual({k for k, _ in self.verdicts('\n'.join((more, less, fill)))}, {'unchecked'})
        for after, value, kind in (('data:200:u8=9', 9, 'held'), ('data:200:u8=9', 5, 'mismatch'),
                                   ('data:200:u32=9', 9, 'held'), ('data:200:u8|=2', 7, 'held'),
                                   ('data:200:u8|=2', 5, 'mismatch'), ('data:zero:200:4', 1, 'unchecked')):
            with self.subTest((after, value)):
                game = FakeGame()
                game.u8(0x200, value)
                self.assertEqual([k for k, _ in self.verdicts(fill + '\n' + after, game=game)], ['unchecked', kind])

    def test_a_filled_field_beside_other_lines(self):
        fill, sets = 'data:200:u8?=5', ['data:1ff:u8=0', 'data:201:u8=0']
        zeroes = ['data:zero:1fe:2', 'data:zero:201:2']
        for lines in ([fill, *sets], [*sets, fill], [fill, *zeroes], [*zeroes, fill]):
            for value, kind in (7, 'held'), (0, 'mismatch'):
                game = FakeGame()
                game.u8(0x200, value)
                got = dict((line, k) for k, line in self.verdicts('\n'.join(lines), game=game))
                beside = 'held' if sets[0] in lines else 'unchecked'
                self.assertEqual(got.pop(fill), kind)
                self.assertEqual([*got.values()], [beside] * 2)
        word = 'data:%x:u8?=5' % (STORE + 1)                     # a flag is one bit of its word
        for flag, want in ('flag:1:0=0', {'mismatch', 'held'}), ('flag:1:8=0', {'unchecked'}):
            self.assertEqual({k for k, _ in self.verdicts(flag + '\n' + word)}, want)

    def test_a_filled_exp(self):
        exp = 0xF8 + 3 * 0x7F8 + 0x7C
        self.check('data:%x:u32?=100' % exp, lambda g: g.u32(exp, 200), lambda g: None)
        self.assertEqual(self.verdicts('data:%x:u8?=100' % exp), [('unchecked', 'data:%x:u8?=100' % exp)])

    def test_only_a_characters_exp_may_be_higher(self):
        level, exp = 0xF8 + 3 * 0x7F8 + 0x7A, 0xF8 + 3 * 0x7F8 + 0x7C
        self.check('data:%x:u32=100' % exp, lambda g: g.u32(exp, 200), lambda g: g.u32(exp, 99))
        self.check('data:%x:u32=0' % exp, lambda g: g.u32(exp, 10), lambda g: g.u32(exp, 101))
        self.check('data:%x:u16=20' % level, lambda g: g.u16(level, 20), lambda g: g.u16(level, 21))
        for part in '%x:u32|=4' % exp, '%x:u16=20' % exp, '%x:u8=1' % (exp + 3):
            self.assertEqual(self.verdicts('data:' + part), [('unchecked', 'data:' + part)])
        self.check('data:%x:u16=20' % (exp + 4), lambda g: g.u16(exp + 4, 20), lambda g: g.u16(exp + 4, 21))
        self.check('data:%x:u8=20' % (exp - 1), lambda g: g.u8(exp - 1, 20), lambda g: g.u8(exp - 1, 21))
        self.check('data:1b5cc:u32=100', lambda g: g.u32(0x1B5CC, 100), lambda g: g.u32(0x1B5CC, 101))

    def test_of_two_lines_for_a_value_the_last_counts(self):
        game = FakeGame().load('flag:1:8=1\ndata:200:u8=3')
        self.assertEqual(self.verdicts('flag:1:8=0\nflag:1:8=1\ndata:200:u8=9\ndata:200:u8=3', game=game),
                         [('held', 'flag:1:8=1'), ('held', 'data:200:u8=3')])

    def test_lines_that_share_bytes(self):
        """Each line is judged by what all of them leave, in their order."""
        store = 'data:%x:u32=6' % STORE
        for text, leaves in (('data:200:u8=1\ndata:200:u8|=4', 5), ('data:200:u8|=4\ndata:200:u8=1', 1),
                             ('data:200:u8|=4\ndata:200:u8|=1', 5), ('data:200:u32=1\ndata:200:u8=2', 2),
                             ('data:200:u8=2\ndata:200:u32=1', 1), ('flag:1:0=1\nflag:1:1=0\n' + store, 6),
                             (store + '\nflag:1:0=1\nflag:1:1=0', 5)):
            with self.subTest(text):
                game = FakeGame()
                at = STORE if 'flag' in text else 0x200
                game.u32(at, leaves)
                self.assertEqual(self.verdicts(text, game=game), [('held', x) for x in text.split('\n')])
                game.u32(at, leaves ^ 7)
                self.assertEqual(self.verdicts(text, game=game), [('mismatch', x) for x in text.split('\n')])
        game = FakeGame()
        game.u32(0x200, 0x902)                                          # wrong only above the byte written later
        self.assertEqual(self.verdicts('data:200:u32=1\ndata:200:u8=2', game=game),
                         [('mismatch', 'data:200:u32=1'), ('held', 'data:200:u8=2')])
        game = FakeGame()
        game.d[0x200] = 1
        self.assertEqual(self.verdicts('data:200:u8|=1\ndata:200:u8|=4', game=game),
                         [('held', 'data:200:u8|=1'), ('mismatch', 'data:200:u8|=4')])

    def test_what_a_later_line_zeroes_is_not_judged(self):
        lines = ['data:%x:u16=5' % at for at in (0x1FE, 0x200, 0x20E, 0x210)] + ['data:zero:200:10', 'data:202:u16=5']
        got = dict((line, kind) for kind, line in self.verdicts('\n'.join(lines)))
        self.assertEqual([got[x] for x in lines], ['mismatch', 'unchecked', 'unchecked', 'mismatch', 'unchecked',
                                                   'mismatch'])
        for text, value, kind in (('data:200:u32=0x10005\ndata:zero:202:2', 0x70005, 'held'),
                                  ('data:200:u32=0x10005\ndata:zero:202:2', 0x10004, 'mismatch'),
                                  ('data:200:u32=0x10005\ndata:zero:1f0:12', 0x10004, 'held'),
                                  ('data:200:u32=0x10005\ndata:zero:1f0:12', 0x5, 'mismatch')):
            game = FakeGame()
            game.u32(0x200, value)
            self.assertEqual(self.verdicts(text, game=game)[1], (kind, text.split('\n')[0]))
        self.assertEqual(self.verdicts('flag:1:8=1\ndata:zero:72e78:1')[1], ('mismatch', 'flag:1:8=1'))
        for at, kind in (('95728:2', 'unchecked'), ('97668:4', 'unchecked'), ('9766c:4', 'mismatch'),
                         ('95700:28', 'mismatch')):
            self.assertEqual(self.verdicts('accept=7\ndata:zero:' + at), [('unchecked', 'data:zero:' + at),
                                                                          (kind, 'accept=7')])

    def test_accepted_missions(self):
        self.check('accept=40', lambda g: g.accept(7, 40), lambda g: g.accept(7), lambda g: None)
        self.check('unaccept=40', lambda g: g.accept(7), lambda g: g.accept(7, 40))
        game = FakeGame()
        game.accept(40, 7)
        game.u16(LIST + 4, 50)                  # past the count: not in the list
        self.assertEqual(self.verdicts('accept=7\naccept=40\naccept=50', game=game),
                         [('held', 'accept=7'), ('held', 'accept=40'), ('mismatch', 'accept=50')])

    def test_a_cleared_list_is_in_the_asked_order(self):
        text = 'accept=99\naccepted=clear\naccept=7\naccept=40'
        for order, want in ((7, 40, 50), ['held', 'held']), ((40, 7), ['mismatch', 'mismatch']), (
                (50, 7, 40), ['mismatch', 'mismatch']), ((7,), ['held', 'mismatch']), ((40,), ['mismatch', 'mismatch']):
            game = FakeGame()
            game.accept(*order)
            self.assertEqual([k for k, _ in self.verdicts(text, game=game)], ['unchecked', *want], order)

    def test_accept_and_unaccept_of_one_mission(self):
        game = FakeGame()
        game.accept(7)
        self.assertEqual(self.verdicts('unaccept=7\naccept=7\naccept=7', game=game), [('held', 'accept=7')])
        self.assertEqual(self.verdicts('accept=8\nunaccept=8\nunaccept=8', game=game), [('held', 'unaccept=8')])
        self.assertEqual(self.verdicts('unaccept=7\naccepted=clear', game=game),
                         [('unchecked', 'accepted=clear'), ('mismatch', 'unaccept=7')])

    def test_stacks(self):
        for typ in STACK_AT:
            with self.subTest(typ):
                self.check('item %d 5 3' % typ, lambda g: g.stack(typ, 5, 3), lambda g: g.stack(typ, 5, 2),
                           lambda g: g.stack(typ, 6, 3), given=True)
        self.check('item 26 5', lambda g: g.stack(26, 5, 1), lambda g: None, given=True)
        self.check('item 26 5 3', lambda g: (g.stack(26, 6, 1), g.stack(26, 5, 9)), given=True, *[
            lambda g: g.stack(26, 5, 2, marks=SEEN | 3 << 27)])       # the marks above the count are no part of it

    def test_the_last_entry_of_each_list(self):
        last = {26: 0x6FAB0 - 12, 28: 0x6FF60 - 12, 27: 0x70D70 - 12, 29: 0x724E0 - 12, 30: 0x72990 - 24,
                25: 0x72BE8 - 12, 31: 0x72E40 - 12, 21: 0x6D530 - 16, 14: 0x2AFC0 - 0x40, 19: 0x3A980 - 0x40,
                5: 0x4A340 - 0x40, 6: 0x59D00 - 0x40, 7: 0x696C0 - 0x40}
        for typ, at in last.items():
            with self.subTest(typ):
                self.check('item %d 5' % typ, lambda g: g.u32(at, 5 | typ << 13 | 1 << 19), lambda g: None, given=True)

    def test_the_same_item_asked_twice_adds_up(self):
        game = FakeGame()
        game.stack(26, 5, 4)
        self.assertEqual(self.verdicts('', 'item 26 5 3\nitem 26 5 1', game), [('held', 'item 26 5 4')])
        self.assertEqual(self.verdicts('', 'item 26 5 3\nitem 26 5 2', game), [('mismatch', 'item 26 5 5')])

    def test_more_than_a_stack_holds(self):
        game = FakeGame()
        game.stack(26, 5, 99)
        (kind, _, detail), = rows('', 'item 26 5 200', game)
        self.assertEqual(kind, 'mismatch')
        self.assertIn('a stack holds 99', detail)

    def test_gear_counts_by_the_piece(self):
        for typ in GEAR_AT:
            with self.subTest(typ):
                self.check('item %d 5 2' % typ, lambda g: (g.piece(typ, 5), g.piece(typ, 5)),
                           lambda g: (g.piece(typ, 5, marks=1 << 27), g.piece(typ, 6)), given=True)
        for typ in range(20, 25):
            self.check('item %d 5 2' % typ,
                       lambda g: [g.u32(0x696C0 + 16 * k, 5 | typ << 13 | 1 << 19) for k in range(2)],
                       lambda g: g.u32(0x696C0, 5 | typ << 13 | 2 << 19), given=True)

    def test_what_is_no_entry_of_a_list(self):
        """An entry of another list's type, one without a count, and one without an id are not items."""
        game = FakeGame()
        for at, typ in (0x6D530, 27), (0x3A980, 6), (0x696C0, 26):
            game.u32(at, 5 | typ << 13 | 1 << 19)
        for at, typ, size in (0x6FF60, 27, 12), (0x4A340, 6, 0x40), (0x2AFC0, 17, 0x40), (0x696D0, 21, 16):
            game.u32(at, 5 | typ << 13)
            game.u32(at + size, typ << 13 | 1 << 19)
        self.assertEqual((readback.items(game.d), readback.gear(game.d)), ({}, []))

    def test_a_stack_in_two_entries(self):
        game = FakeGame()
        game.stack(26, 5, 60), game.stack(26, 5, 40)
        self.assertEqual(readback.items(game.d), {(26, 5): 100})

    def test_the_whole_word_of_an_entry(self):
        self.assertEqual(readback.unpack(0x1ABC | 0x35 << 13 | 0xA5 << 19 | 0x1F << 27), (0x1ABC, 0x35, 0xA5))

    def test_items_without_a_list(self):
        self.check('item 65 5', lambda g: g.d.__setitem__(0x9D864 + 5, 1), lambda g: g.d.__setitem__(0x9D864 + 6, 1),
                   given=True)
        self.assertEqual(self.verdicts('', 'item 40 5'), [('unchecked', 'item 40 5 1')])
        game = FakeGame()
        game.d[0x9D864 + 256] = 1                                       # past the 255 ids
        self.assertEqual(self.verdicts('', 'item 65 256', game), [('mismatch', 'item 65 256 1')])

    def test_worn_gear(self):
        for who, typ in (0, 6), (11, 2), (22, 5):
            with self.subTest((who, typ)):
                self.check('equip %d %d 5' % (who, typ), lambda g: (g.piece(typ, 5), g.equip(who, typ, 5)),
                           lambda g: (g.piece(typ, 5), g.piece(typ, 6), g.equip(who, typ, 6)),     # another piece
                           lambda g: (g.piece(typ, 5), g.equip((who + 1) % 23, typ, 5)),    # on someone else
                           lambda g: (g.piece(typ, 5), g.equip(who, typ, 5, serial=9)),     # not the one in the box
                           lambda g: g.piece(typ, 5), given=True)                           # not worn

    def test_a_worn_piece_of_another_type(self):
        game = FakeGame()
        game.piece(2, 5)
        game.equip(0, 2, 5)
        game.u32(game.slot(0, 2) + 4, 1 << 6 | 3)
        (kind, _, detail), = rows('', 'equip 0 2 5', game)
        self.assertEqual((kind, detail), ('mismatch', 'wears type 3, id 5'))

    def test_a_piece_put_on_later_counts(self):
        game = FakeGame().load('', 'item 2 5 1\nequip 0 2 5\nitem 2 6 1\nequip 0 2 6')
        self.assertEqual(self.verdicts('', 'equip 0 2 5\nequip 0 2 6', game), [('held', 'equip 0 2 6')])

    def test_skells_and_fuel(self):
        game = FakeGame()
        game.skell(fuel=3000)
        game.skell(fuel=3000)
        self.assertEqual(self.verdicts('', 'skell 51\nskell 52 0 1 0\nfuel 3000', game),
                         [('held', 'skell x2'), ('held', 'fuel 3000')])
        self.assertEqual(self.verdicts('', 'skell 51\nskell 52\nskell 53\nfuel 2000', game),
                         [('mismatch', 'skell x3'), ('mismatch', 'fuel 2000')])
        for amount, verdict in (2900, 'held'), (2899, 'mismatch'), (3001, 'mismatch'):      # it fills up slowly
            self.assertEqual(self.verdicts('', 'fuel %d' % amount, game), [(verdict, 'fuel %d' % amount)])
        self.assertEqual(self.verdicts('', 'fuel 0'), [('mismatch', 'fuel 0')])
        self.assertEqual(self.verdicts('', 'fuel 100\nfuel 3000', game), [('held', 'fuel 3000')])
        for later, row in ('skell 51', ('held', 'skell x1')), ('fuel full', ('unchecked', 'fuel full')):
            self.assertEqual(self.verdicts('', 'fuel 100\n' + later, game), [('unchecked', 'fuel 100'), row])
        game.skell(fuel=5), game.skell(fuel=3000)
        self.assertEqual(self.verdicts('', 'fuel 3000', game), [('mismatch', 'fuel 3000')])
        big = FakeGame()
        big.skell(fuel=123456788)                                       # kept as a float32, 123456784
        self.assertEqual(self.verdicts('', 'fuel 123456788', big), [('held', 'fuel 123456788')])
        self.assertEqual(readback.skells(game.d), [(0, 7, 3000.0), (1, 7, 3000.0), (2, 7, 5.0), (3, 7, 3000.0)])

    def test_flight(self):
        self.check('flight', lambda g: g.flag(1, 35344, 1), lambda g: g.flag(1, 35345, 1), given=True)

    def test_what_a_dump_cannot_show(self):
        given = 'fuel full\nstatus MONEY 1 5\nevent xs01010100\nride 1000\nchaptertitle 1051'
        self.assertEqual({k for k, _ in self.verdicts('data:zero:1b600:40\naccepted=clear', given)}, {'unchecked'})
        self.assertEqual(len(self.verdicts('data:zero:1b600:40\naccepted=clear', given)), 7)

    def test_lines_the_game_leaves_out(self):
        state = ('scenario=x', 'flag:0:1=1', 'flag:3:1=1', 'flag:1:65536=1', 'flag:2:1=4', 'flag:1:1', 'data:201:u16=1',
                 'data:200:u8=256', 'data:200:u8=', 'data:b0000:u8=1', 'data:200:u64=1', 'data:201:u16?=1',
                 'data:200:u8?=256', 'data:200:u8??=1', 'data:zero:200:0', 'data:zero:b0000:10', 'data:zero:afff0:11',
                 'accept=0', 'accept=65536', 'unaccept=0', 'flag:1:1=-1', 'scenario=08', 'hello',
                 'data:200:u8=' + '9' * 5000)
        given = ('item 26', 'item 256 5', 'item 26 0', 'item 26 65536', 'item 26 5 0', 'item 26 5 1000',
                 'item 26 5 1 1', 'item 26 x', 'item 26 5 -1', 'equip 0 0 5', 'equip 0 8 5', 'equip 23 1 5',
                 'equip 0 1', 'equip 0 1 0', 'equip 0 1 8192', 'skell', 'skell 0', 'skell 65536', 'skell 51 23',
                 'skell 51 0 2', 'skell 51 0 1 2', 'skell 51 0 1 1 1', 'fuel', 'fuel lots', 'fuel 1.2.3',
                 'fuel 1000000000', 'fuel 999999999', 'fuel ' + '9' * 40, 'item 26\xa05 1', '\x0c', 'fuel 5 5',
                 'status', 'status money 1 5', 'status MONEY 1', 'status %s 1 5' % ('A' * 24), 'event', 'event a b',
                 'event ' + 'a' * 24, 'ride 0', 'ride 65536', 'ride 5 0', 'ride 5 256', 'chaptertitle 999',
                 'chaptertitle 2000', 'chaptertitle 1051 36001', 'wings', 'flight 1', 'item 26 5' + ' ' * 502 + '1')
        for text, lines in (0, state), (1, given):
            for line in lines:
                with self.subTest(line):
                    (kind, _, detail), = rows(*(('', line) if text else (line, '')))
                    self.assertEqual((kind, detail), ('mismatch', compare.NOT_A_LINE))

    def test_the_highest_numbers_the_game_takes(self):
        for line in ('item 255 65535 999', 'equip 22 7 8191', 'skell 65535 22 1 1', 'ride 65535 255',
                     'status MONEY_1 1 5', 'chaptertitle 1999 36000', 'event ' + 'a' * 23, 'fuel 999999900',
                     'item 26 5' + ' ' * 501 + '1'):
            with self.subTest(line):
                self.assertNotIn(compare.NOT_A_LINE, [x for _, _, x in rows('', line)])

    def test_lines_past_what_the_game_takes(self):
        for n, state, given in (16384, 'flag:1:8=0\n', ''), (4096, '', 'item 65 5\n'):
            game = FakeGame()
            game.d[0x9D864 + 5] = 1
            for more in 0, 1:
                res = rows('no line\n' * bool(state) + state * (n + more), given * (n + more), game)
                self.assertEqual(sum('it takes %d' % n in x for _, _, x in res), more)


class StateTest(unittest.TestCase):
    """States savegen.py makes, loaded into the fake game."""

    def made(self):
        sp = F.spec()
        kind = {'CC31335A': 2}
        sp['AMR_PcList'] = (['CC31335A'], {40: kind, 41: kind})
        sp['WPN_PcList'] = (['4EAEE32C'], {18: {'4EAEE32C': 1}})
        sp['ITM_MaterialList'] = (['A'], {5: {}})
        with tempfile.TemporaryDirectory() as tmp:
            bdat, out = Path(tmp) / 'common.bdat', Path(tmp) / 'ch05.txt'
            bdat.write_bytes(F.bdat_bytes(sp))
            with contextlib.redirect_stderr(io.StringIO()):
                savegen.main(['--bdat', str(bdat), 'state', '--after', '5', '--funds', '500', '--affinity', 'Elma=3',
                              '--party', 'Elma,Lin', '--division', '4', '--skells', 'license', '--fuel', '900',
                              '--items', 'material:5x7', '--gear', 'cross:armor:40,Elma:armor:41,cross:weapon:18',
                              '--out', str(out)])
            return out.read_text(), Path(str(out) + '.grant.txt').read_text()

    def test_every_line_of_a_made_state_is_checked(self):
        state, given = self.made()
        d = FakeGame().load(state, given).d
        res = compare.compare(state, given, d)
        self.assertEqual({k for k, _, _ in res.rows}, {'held'})
        lines = [x for x in (state + given).splitlines() if not x.startswith('#')]
        self.assertGreater(len(lines), 100)
        self.assertEqual({line for _, line, _ in res.rows}, {'skell x1' if x.startswith('skell') else x for x in lines})

    def test_each_line_that_is_missing_shows_and_only_that_one(self):
        """The save made without one of the lines: a mismatch for that line, and for no other unless the two belong
        together (a piece worn that is not had, fuel without a Skell)."""
        state, given = self.made()
        for n, line in enumerate(state.splitlines()[1:], 1):
            if line.endswith('=0'):
                continue                                             # a new game has 0 there anyway
            lines = state.splitlines()
            del lines[n]
            d = FakeGame().load('\n'.join(lines), given).d
            bad = [x for kind, x, _ in compare.compare(state, given, d).rows if kind == 'mismatch']
            self.assertEqual(bad, [line])
        for n, line in enumerate(given.splitlines()[1:], 1):
            lines = given.splitlines()
            del lines[n]
            d = FakeGame().load(state, '\n'.join(lines)).d
            bad = [x for kind, x, _ in compare.compare(state, given, d).rows if kind == 'mismatch']
            self.assertIn('skell x1' if line.startswith('skell') else line, bad)

    def test_a_new_game_holds_next_to_nothing(self):
        state, given = self.made()
        res = compare.compare(state, given, FakeGame().d)
        zero = sum(x.endswith('=0') for x in state.splitlines())
        self.assertEqual(res.count('held'), zero)


class CommandTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dir = Path(tmp.name)
        self.asked, self.dump = self.dir / 's.txt', self.dir / 'gamedata.bin'
        self.asked.write_text('scenario=5\ndata:zero:1b600:40\n')
        self.game = FakeGame().load('scenario=5')
        self.game.stack(26, 5, 3)

    def run_it(self, *args):
        self.dump.write_bytes(self.game.d)
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            code = compare.main(['--asked', str(self.asked), '--dump', str(self.dump), *args])
        return code, out.getvalue().splitlines()

    def test_held(self):
        self.assertEqual(self.run_it(), (0, [NO_GRANTS, 'compare: 1 of 1 held, 0 mismatches, 1 unchecked']))
        code, out = self.run_it('-v')
        self.assertEqual((code, len(out)), (0, 3))
        self.assertTrue(out[1].startswith('unchecked data:zero:1b600:40: '))

    def test_the_grant_file_beside_the_state_is_taken(self):
        beside = self.dir / 's.txt.grant.txt'
        beside.write_text('item 26 5 4\n')
        self.assertEqual(self.run_it(), (1, ['mismatch item 26 5 4: want at least 4, got 3',
                                             'compare: 1 of 2 held, 1 mismatches, 1 unchecked']))
        other = self.dir / 'other.txt'
        other.write_text('item 26 5 3\n')
        self.assertEqual(self.run_it('--grants', str(other)), (0, ['compare: 2 of 2 held, 0 mismatches, 1 unchecked']))

    def test_a_byte_order_mark(self):
        """The game skips one in a grant file, but not in a state file. Shown in plain ASCII, whatever the code page."""
        self.asked.write_text('scenario=5\n', encoding='utf-8-sig')
        (self.dir / 's.txt.grant.txt').write_text('item 26 5 3\n', encoding='utf-8-sig')
        code, out = self.run_it()
        self.assertEqual((code, out[-1]), (1, 'compare: 1 of 2 held, 1 mismatches, 0 unchecked'))
        self.assertTrue(out[0].startswith('mismatch \\ufeffscenario=5: '))

    def test_details_name_the_values(self):
        for text, detail in ('flag:4:9=5', 'want 5, got 0'), ('data:200:u8|=4', 'want 4, got 0'):
            self.assertEqual(rows(text)[0][2], detail)

    def test_bytes_are_read_as_the_game_reads_them(self):
        self.asked.write_bytes(b'# \xe9\r\ndata:200:u8=0\r\n')
        self.assertEqual(self.run_it()[0], 0)
        self.asked.write_bytes(b'data:200:u8=0\rdata:201:u8=0')              # one line for the game
        code, out = self.run_it()
        self.assertEqual((code, out[-1]), (1, 'compare: 0 of 1 held, 1 mismatches, 0 unchecked'))

    def test_what_can_not_be_used(self):
        code, out = self.run_it('--grants', str(self.dir / 'no\u0436ne.txt'))
        self.assertEqual((code, out[-1].isascii()), (2, True))
        self.assertEqual(self.run_it('--grants', '')[0], 2)
        self.asked.write_text('# nothing\ndata:zero:1b600:40\ndata:200:u8|=0\n')
        self.assertEqual(self.run_it(), (2, [NO_GRANTS, 'compare: 0 of 0 held, 0 mismatches, 2 unchecked']))
        self.asked.write_text('scenario=5\n')
        self.game.d = self.game.d[:-1]
        code, out = self.run_it()
        self.assertEqual(code, 2)
        self.assertIn('not a whole game data dump', out[0])


class RuntimeTest(unittest.TestCase):
    """The numbers the runtime has too (runtime/flag_store.h, dev_grant.c, dev_state.c)."""

    def test_same_as_the_runtime(self):
        defined = {}
        for name in 'flag_store.h', 'dev_grant.c', 'dev_state.c':
            text = (ROOT / 'runtime' / name).read_text(encoding='utf-8')
            found = re.findall(r'^#define (\w+) (0x[0-9A-Fa-f]+|\d+)u?\b', text, re.M)
            defined.update((n, int(v, 0)) for n, v in found)
        ours = {'GAME_DATA_SIZE': readback.SIZE, 'HANGAR': readback.HANGAR, 'HANGAR_SLOTS': readback.HANGAR_SLOTS,
                'HANGAR_REC': readback.HANGAR_REC, 'BOX_REC': readback.GEAR_REC, 'BOX_COUNT': readback.GEAR_COUNT,
                'CHAR_BASE': K.CHAR_BASE, 'CHAR_SIZE': K.CHAR_SIZE, 'EQUIP_SLOTS': K.EQUIP_SLOTS,
                'EQUIP_REC': K.EQUIP_REC, 'FLIGHT_FLAG': K.FLIGHT_FLAG, 'MAX_GRANTS': compare.DEV_GRANT_MAX,
                'MAX_SETTINGS': compare.DEV_STATE_MAX}
        self.assertEqual({k: defined.get(k) for k in ours}, ours)

    def test_every_word_the_generator_writes_is_known(self):
        self.assertLessEqual(set(grants.WORDS), {*compare.GRANT_LINES, 'fuel', 'event'})


if __name__ == '__main__':
    unittest.main()
