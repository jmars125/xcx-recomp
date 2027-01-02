"""runtime/game_tables.c through tests/game_tables_check.c: arts, classes, characters, weapons and hair read from made-up tables, the
game's language, a mod's copy, and damaged files. No game files: the tables are written here.

    python tests/game_tables_test.py    (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one, unless
                                         XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import subprocess
import tempfile
import unittest
from pathlib import Path

from bdat_fixture import Table, write_file
from wasm_draw_test import clang

ROOT = Path(__file__).resolve().parent.parent
NAME, UI, INDEX, WORDS = 0x25EFA387, 0x41A318B6, 0x077F34F0, 0xDBAF43F0
POWER = (0x4EABBEFE, 0x90D4C259, 0xE43D4373, 0xC4A9730D, 0xC0AC5880)
RECHARGE = (0x7562AD88, 0x9993216F, 0xBD2FC53B, 0x0A50365D, 0x02162C02)


def common(power=100):
    """Three arts from row 5 on, the second an empty row; the last with a picture past the sheet's end. Two classes, hair, a color, weapons."""
    return [
        Table(0x11111111, [(0x22222222, 2)], [(1,)]),   # one nobody asks for
        # name, about, range, weapon, UI, kind, buff, element, TP
        Table(0xED8A5CFC, [(NAME, 2), (0x26F3523B, 2), (0x00CF3E60, 2), (0x83E79816, 1), (UI, 2), (0xFF8C8E73, 1), (0x853465F4, 2), (0x1221C4ED, 1), (0x226EA079, 2)],
              [(1, 2, 3, 8, 10, 1, 300, 2, 0), (1, 0, 0, 0, 10, 1, 0, 0, 0), (4, 0, 0, 13, 12, 5, 0, 0, 3000)], base=5),
        Table(0x579E882D, [(h, 2) for h in POWER + RECHARGE], [tuple(power + 10 * i for i in range(5)) + tuple(600 - 30 * i for i in range(5))] * 3, base=5),
        Table(0xA8F92B3C, [(INDEX, 2)], [(7,), (3,), (999,)], base=10),
        Table(0x7CFF813B, [(NAME, 2), (UI, 2), (0xD94A52F4, 1), (0x8D8631DD, 1), (0x66CA49D3, 1)], [(1, 11, 10, 2, 8), (0, 11, 10, 2, 8), (2, 12, 15, 1, 7)]),
        Table(0xB9F05EBB, [(NAME, 2)], [(1,), (2,), (9,)], base=0),   # the third names a row that isn't there
        Table(0x6820913C, [(0x56553282, 1)], [(2,), (0,), (9,)]),
        Table(0xB81DF083, [(0x5CCE0715, 2)], [(1,), (2,), (3,)]),
        Table(0x10524A4D, [(0xFC719450, 2)], [(0,), (143,), (144,)]),   # the last is past the sheet
        Table(0xAB60F3B1, [(0xD6D7782B, 1), (0xADE175DC, 1), (0xB5E8EBFD, 1), (0x7FC7E87D, 1)], [(1, 2, 3, 4), (10, 20, 30, 128)]),
    ]


def words(lang):
    say = lambda *w: [(f'{x} {lang}'.encode() if x else b'',) for x in w]   # noqa: E731
    return [Table(0x7AF5D23D, [(WORDS, 7)], say('Cut', 'It cuts', 'Near', 'Glow')), Table(0xFB8ED214, [(WORDS, 7)], say('Fighter', 'Mage')),
            Table(0xA7C89DCF, [(WORDS, 7)], say('You', 'Friend'))]


class GameTables(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                raise AssertionError('no clang (XCX_CLANG)')
            raise unittest.SkipTest('no clang')
        tmp = tempfile.TemporaryDirectory(ignore_cleanup_errors=True)
        cls.addClassCleanup(tmp.cleanup)
        cls.dir = Path(tmp.name)
        cls.exe, cls.env = cls.dir / 'check.exe', dict(os.environ, PATH=str(Path(cc).parent) + os.pathsep + os.environ.get('PATH', ''))
        subprocess.run([cc, '-O1', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-bitwise-instead-of-logical', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                        '-fsanitize-trap=undefined', '-I', ROOT / 'runtime', ROOT / 'tests' / 'game_tables_check.c', '-o', cls.exe], check=True, env=cls.env)
        for name, tables in (('common', common()), ('us', words('en')), ('ge', words('de')), ('sp', words('es')), ('mod', common(700)), ('both', common() + words('en'))):
            (cls.dir / f'{name}.bdat').write_bytes(write_file(tables))

    def run_it(self, language, how='plain', folder=None):
        r = subprocess.run([self.exe, folder or self.dir, language, how], capture_output=True, text=True, env=self.env, timeout=60)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        return r.stdout.splitlines()

    def test_what_it_reads(self):
        self.assertEqual(self.run_it('us'), [
            'log: game tables: asked for before the game has read them: no facts of arts and classes until then',
            'early: 0 0 0', 'early: 0 0 0', 'early: 0 0 0',
            'log: game tables: 2 arts, 2 classes and 8 texts from bdat/us/common_ms.bdat in 0.0 ms',
            'art 5: Cut en|It cuts en|Near en tp 0 buff 300 weapon 8 kind 1 element 2 cell 6 ring 0 100/600 110/570 120/540 130/510 140/480',
            'art 7: Glow en|-|- tp 3000 buff 0 weapon 13 kind 5 element 0 cell -1 ring 1 100/600 110/570 120/540 130/510 140/480',
            'class 1: Fighter en cell 3 rank 10 weapons 2 8',
            'class 3: Mage en cell -1 rank 15 weapons 1 7',
            'pc 0: You en', 'pc 1: Friend en',
            'weapon 1: 2', 'weapon 3: 9',
            'face 1: 0 color 10 20 30 128, 128', 'face 2: 143 color 10 20 30 128, 128',
            'texts: 8, version 1, reads 2'])

    def test_the_language(self):
        for language, says in (('ge', 'de'), ('sp', 'es')):   # the file the game has read
            self.assertIn(f'pc 1: Friend {says}', self.run_it(language), language)

    def test_a_mods_copy(self):
        self.assertTrue(any(line.startswith('art 5:') and line.endswith('700/600 710/570 720/540 730/510 740/480') for line in self.run_it('us', 'mod')))
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:   # one that is no table file: the game's own, and the log says so
            for name, data in (('common', write_file(common())), ('us', write_file(words('en'))), ('mod', b'not a table file at all')):
                (Path(tmp) / f'{name}.bdat').write_bytes(data)
            out = self.run_it('us', 'mod', tmp)
            self.assertTrue(any("can't be read; the game's own is used" in line for line in out), out)
            self.assertTrue(any(line.startswith('art 5:') and '100/600' in line for line in out), out)

    def test_no_file(self):
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            out = self.run_it('us', folder=tmp)
        self.assertEqual(out[4:], ['log: game tables: not read (no bdat/common.bdat): mods get no facts of arts and classes', 'texts: 0, version 0, reads 1'])   # asked once

    def test_no_texts(self):
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            (Path(tmp) / 'common.bdat').write_bytes(write_file(common()))
            out = self.run_it('us', folder=tmp)
        self.assertEqual(out[4:6], ['log: game tables: no texts (no bdat/us/common_ms.bdat): no classes, and arts and characters have no names',
                                    'log: game tables: 2 arts, 0 classes and 0 texts from bdat/us/common_ms.bdat in 0.0 ms'])
        self.assertTrue(out[6].startswith('art 5: -|-|- tp 0 buff 300'), out)

    def test_a_picture_row_there_is_none_of(self):
        """A class and a hairstyle whose picture is a row the table of pictures does not have: no picture, not the first one. And a text that is too long."""
        tables, texts = common(), words('en')
        tables[4] = Table(0x7CFF813B, [(NAME, 2), (UI, 2), (0xD94A52F4, 1), (0x8D8631DD, 1), (0x66CA49D3, 1)], [(1, 50, 10, 2, 8)])
        tables[7] = Table(0xB81DF083, [(0x5CCE0715, 2)], [(1,), (50,)])
        texts[2] = Table(0xA7C89DCF, [(WORDS, 7)], [(b'x' * 600,), (b'x' * 601,)])
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            for name, data in (('common', tables), ('us', texts)):
                (Path(tmp) / f'{name}.bdat').write_bytes(write_file(data))
            out = self.run_it('us', folder=tmp)
        self.assertIn('class 1: Fighter en cell -1 rank 10 weapons 2 8', out)
        self.assertEqual([x.split()[1] for x in out if x.startswith('face ')], ['1:'])
        self.assertEqual([x for x in out if x.startswith('pc ')], ['pc 0: ' + 'x' * 600])
        self.assertIn('log: game tables: 1 texts of more than 600 bytes left out', out)

    def test_a_picture_table_whose_rows_are_not_in_the_file(self):
        """Its header says there are rows, and where: past the end. No picture then, not the first one."""
        data = bytearray(write_file(common()))
        for i in range(int.from_bytes(data[8:12], 'little')):
            at = int.from_bytes(data[16 + 4 * i:20 + 4 * i], 'little')
            words_at = at + int.from_bytes(data[at + 40:at + 44], 'little')
            if int.from_bytes(data[words_at + 1:words_at + 5], 'little') in (0xA8F92B3C, 0x10524A4D):   # the pictures of arts and classes, of hair
                data[at + 32:at + 36] = (0x7FFFFF00).to_bytes(4, 'little')
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            (Path(tmp) / 'common.bdat').write_bytes(data)
            (Path(tmp) / 'us.bdat').write_bytes(write_file(words('en')))
            out = self.run_it('us', folder=tmp)
        self.assertIn('class 1: Fighter en cell -1 rank 10 weapons 2 8', out)
        self.assertFalse([x for x in out if x.startswith('face ')], out)

    def test_damaged_files(self):
        self.assertEqual(self.run_it('us', 'damage'), ['damage done'])


if __name__ == '__main__':
    unittest.main()
