"""Mods the library withdrew (runtime/mod_withdrawn.h, mod_library.c): the "withdrawn" records of index-4.json, what the game
remembers of them in mod-withdrawn.txt, and which installed mods they are about, also at a start with no library. The game's
code runs in tests/mod_library_scan.c, on made-up mods and a made-up library.

    python tests/mod_withdrawn_test.py      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tests')]

import mod_library_keep_test as keep  # noqa: E402
from mod_library_keep_test import hosted, put, tree  # noqa: E402

DAY = '2027-02-14'


def record(id_, reason='broken', date=DAY, **more):
    return dict(id=id_, reason=reason, date=date, **more)


@unittest.skipUnless(keep.base.clang(), 'clang is not installed')
class Withdrawn(unittest.TestCase):
    library_of = keep.Both.library

    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(cls.tmp.cleanup)
        cls.built = keep.base.ModsTest.scan_exe(cls)

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.dest = Path(tmp.name) / 'XCX'
        self.root = self.dest / 'mods'
        self.root.mkdir(parents=True)
        self.lib = Path(tmp.name) / 'lib'
        self.lib.mkdir()
        self.exe = self.dest / self.built.name   # mod-withdrawn.txt is beside the exe: one per test
        shutil.copy2(self.built, self.exe)
        self.file = self.dest / 'mod-withdrawn.txt'

    def run_game(self, script=' ', **env):
        env = dict({k: v for k, v in os.environ.items() if not k.startswith('XCX_')}, XCX_MOD_DIR=str(self.root),
                   XCX_TEST_SERVE=str(self.lib), XCX_MODLIB_SCRIPT=script, XCX_TEST_LOG='1', **env)
        r = subprocess.run([str(self.exe)], env=env, capture_output=True, text=True, encoding='utf-8', timeout=120)
        self.assertEqual(r.returncode, 0, r.stdout + r.stderr)
        out = r.stdout.splitlines()
        self.said = [line[4:] for line in out if line.startswith('log ') and 'withdrawn' in line]
        return out

    def matched(self, **env):
        """{id: (reason, date, some)} of the rows a record is about, after a read of the library."""
        out = self.run_game('withdrawn -', **env)
        return {p[1]: (p[2], p[3], int(p[4])) for p in (line.split() for line in out) if p[0:1] == ['withdrawn']}

    def started(self):
        """The ids a start names, from the file alone."""
        self.run_game(XCX_TEST_WITHDRAWN_START='1')
        return sorted(line.split()[2] for line in self.said)

    def records(self, *records, mods=(), **top):
        """The library's index-4.json with these records."""
        self.library_of(*mods)
        index = self.lib / 'index-4.json'
        data = json.loads(index.read_text(encoding='utf-8'))
        if records:
            data['withdrawn'] = list(records)
        data.update(top)
        index.write_text(json.dumps(data), encoding='utf-8')
        return index

    def copy(self, id_, version='1.0.0', source='library', on=False, **ini):
        """An installed mod, as either manager leaves one."""
        lines = dict(name=id_.title(), author='a', version=version, kind='romfs', source=source, **ini)
        put(self.root / id_, {'mod.json': b'{"logic": {}}',
                              'library.ini': ''.join(f'{k} = {v}\n' for k, v in lines.items() if v is not None).encode()})
        if on:
            with open(self.root / 'romfs-enabled.txt', 'a', encoding='utf-8') as f:
                f.write(id_ + '\n')

    # ---- which copies a record is about

    def test_a_copy_from_the_library_or_a_web_page_only(self):
        for id_, source in (('shelf', 'library'), ('paged', 'https://example.invalid/1'), ('hand', 'folder'), ('zipped', 'zip'),
                            ('added', 'archive'), ('local', 'local'), ('bare', None)):
            self.copy(id_, source=source)
        put(self.root / 'plain', {'mod.json': b'{"logic": {}, "version": "1.0.0"}'})   # a folder put there by hand
        self.records(*(record(i) for i in ('shelf', 'paged', 'hand', 'zipped', 'added', 'local', 'bare', 'plain', 'absent')))
        self.assertEqual(sorted(self.matched()), ['paged', 'shelf'])

    def test_an_install_from_the_library_is_matched_and_nothing_changes_it(self):
        mod = hosted('shelf', '1.0.0')
        self.records(mods=[mod])
        self.run_game('install shelf;switch-on shelf')
        before = tree(self.root / 'shelf'), (self.root / 'romfs-enabled.txt').read_bytes()
        self.records(record('shelf', 'unsafe'))
        self.assertEqual(self.matched(), {'shelf': ('unsafe', DAY, 0)})
        self.assertEqual(self.said[-1], f'mod library: shelf (every version) was withdrawn from the library (unsafe, {DAY}); it is on')
        self.assertEqual((tree(self.root / 'shelf'), (self.root / 'romfs-enabled.txt').read_bytes()), before)

    def test_versions_are_the_exact_ones_named(self):
        for id_, version in (('a', '1.2.0'), ('b', '1.2.1'), ('c', '1.2'), ('d', '1.2.0.0'), ('e', None), ('f', '1')):
            self.copy(id_, version=version)
        listed = ['1.2.0', '1.3.0']
        self.records(*(record(i, versions=listed) for i in 'abcde'), record('f', versions=['1.0']))
        self.assertEqual(self.matched(), {'a': ('broken', DAY, 1)})

    def test_an_entry_still_listed_at_a_higher_version(self):
        self.copy('shelf', version='1.0.0')
        self.records(record('shelf', 'saves', versions=['1.0.0']), mods=[hosted('shelf', '1.1.0')])
        self.assertEqual(self.matched(), {'shelf': ('saves', DAY, 1)})
        self.assertIn('shelf 1.0.0 was withdrawn', self.said[-1])
        self.copy('shelf', version='1.1.0')
        self.assertEqual(self.matched(), {})

    def test_parts(self):
        # a folded entry's parts install as <entry>.<part>, each naming both in library.ini
        for part in ('one', 'two'):
            self.copy(f'pack.{part}', group='pack', part=part, source='https://example.invalid/1')
        self.records(record('pack', part='one'))
        self.assertEqual(sorted(self.matched()), ['pack.one'])
        self.records(record('pack', 'author'))   # the whole entry: its parts with it
        self.assertEqual({k: v[0] for k, v in self.matched().items()}, {'pack.one': 'author', 'pack.two': 'author'})
        for order in (1, -1):   # a part's own record counts before its entry's, wherever they stand
            self.records(*[record('pack', 'author'), record('pack', 'saves', part='two')][::order])
            self.assertEqual({k: v[0] for k, v in self.matched().items()}, {'pack.one': 'author', 'pack.two': 'saves'})

    def test_an_id_with_dots_is_no_part(self):
        self.copy('a.b')
        self.records(record('a', part='b'))
        self.assertEqual(self.matched(), {})
        self.records(record('a.b'))
        self.assertEqual(list(self.matched()), ['a.b'])

    def test_a_record_that_says_too_little_is_left_out(self):
        for id_ in ('shelf', 'other'):
            self.copy(id_)
        self.records({'id': 'shelf'}, {'id': 'shelf', 'reason': 'broken'}, record('shelf', reason='Not A Word'),
                     record('shelf', part='x' * 60), record('shelf', versions='1.0.0'), record('shelf', versions=[]), 7, 'shelf',
                     record('shelf' + 'x' * 90), record('other', 'reason', unknown={'later': [1]}))
        self.assertEqual(self.matched(), {'other': ('reason', DAY, 0)})   # a later reason is still a withdrawal
        # every record but other's: 7 and 'shelf' too
        self.assertIn('mod library: 9 of the withdrawn records or versions could not be used and are left out', self.said)
        self.records(None, {})
        self.matched()
        self.assertIn('mod library: 2 of the withdrawn records or versions could not be used and are left out', self.said)

    def test_a_part_that_is_no_part_id_never_means_the_whole_entry(self):
        self.copy('pack.one', group='pack', part='one')
        self.copy('pack')
        for part in ('-', '', 7, None, ['one'], 'One', '1one', 'x' * 33):
            with self.subTest(part=part):
                self.records(record('pack', part=part))
                self.assertEqual(self.matched(), {})
                self.assertEqual(self.started(), [])   # nor after it was remembered

    def test_later_reasons_and_bad_dates(self):
        for id_ in ('a', 'b', 'c', 'd', 'e'):
            self.copy(id_)
        self.records(record('a', 'save-loss2'), record('b', 'x' * 30), record('c', date=DAY + 'T10:00'),
                     record('d', date='----------'), record('e', '-x'))
        kept = {'a': ('save-loss2', DAY, 0), 'b': ('other', DAY, 0)}
        self.assertEqual(self.matched(), kept)
        self.assertEqual(self.started(), ['a', 'b'])

    def test_records_past_the_most_are_said(self):
        self.copy('first')
        self.copy('last')
        many = [record('first')] + [record(f'm{i}') for i in range(254)] + [record('last')]
        self.records(*many)
        self.assertEqual(sorted(self.matched()), ['first', 'last'])
        self.assertFalse([line for line in self.said if 'left out' in line], self.said)
        self.records(record('one-more'), *many)
        self.assertEqual(list(self.matched()), ['first'])
        self.assertIn('mod library: 1 of the withdrawn records or versions could not be used and are left out', self.said)

    def test_a_record_with_more_versions_than_the_library_allows(self):
        self.copy('shelf')
        self.records(record('shelf', versions=['1.0.0'] + [f'9.9.{i}' for i in range(300)]))
        self.assertEqual(self.matched(), {'shelf': ('broken', DAY, 1)})
        self.records(record('shelf', versions=['1.0.0'] + [f'9.9.{i}' for i in range(2000)]))
        self.assertEqual(self.matched(), {})
        self.assertTrue([line for line in self.said if 'left out' in line], self.said)

    def test_notes_past_the_room_are_left_out_alone(self):
        self.copy('shelf')
        self.records(record('shelf', 'unsafe', note={f'x-{chr(97 + i)}': 'n' * 180 for i in range(26)}))
        self.assertEqual(self.matched(), {'shelf': ('unsafe', DAY, 0)})
        notes = [x for x in self.file.read_text(encoding='utf-8').splitlines() if x.startswith('note ')]
        self.assertTrue(20 < len(notes) < 26, len(notes))

    def test_a_cut_word_in_the_file_is_no_record(self):
        self.copy('shelf')
        self.file.write_text(f'mod shelf - broken {DAY} somewhat\n', encoding='utf-8')
        self.run_game(XCX_TEST_WITHDRAWN_START='1')
        self.assertEqual(self.said, ['mod library: 1 of the withdrawn records or versions could not be used and are left out'])

    def test_a_file_that_cannot_be_read(self):
        self.copy('shelf')
        self.file.mkdir()
        self.run_game(XCX_TEST_WITHDRAWN_START='1')
        self.assertEqual(self.said, ["mod library: mod-withdrawn.txt can't be read"])
        self.records(record('shelf'))
        self.assertEqual(self.matched(), {'shelf': ('broken', DAY, 0)})   # for this run
        self.assertTrue(self.file.is_dir())

    def test_a_comment_of_the_players_stays(self):
        self.copy('shelf')
        self.records(record('shelf'))
        self.matched()
        with open(self.file, 'a', encoding='utf-8') as f:
            f.write('# mine\n')
        for reason in ('saves', 'author'):
            self.records(record('shelf', reason))
            self.matched()
            lines = self.file.read_text(encoding='utf-8').splitlines()
            self.assertEqual((lines.count('# mine'), len([x for x in lines if x.startswith('# Mods')])), (1, 1), lines)

    # ---- what is remembered

    def test_a_start_matches_from_the_file_with_no_library(self):
        self.copy('shelf', on=True)
        self.records(record('shelf'))
        self.assertEqual(self.matched(), {'shelf': ('broken', DAY, 0)})
        shutil.rmtree(self.lib)
        self.assertEqual(self.started(), ['shelf'])
        self.assertTrue(self.said[0].endswith('it is on'), self.said)

    def test_a_start_without_the_file_says_nothing_and_makes_none(self):
        self.copy('shelf')
        self.assertEqual((self.started(), self.file.exists()), ([], False))
        self.records()
        self.assertEqual((self.matched(), self.file.exists()), ({}, False))

    def test_a_match_is_logged_once_in_a_run(self):
        self.copy('shelf')
        self.records(record('shelf'))
        self.run_game('withdrawn -;switch-on shelf;withdrawn -;switch-off shelf;withdrawn -')
        self.assertEqual(len(self.said), 1, self.said)

    def test_a_long_id_is_not_cut_to_a_shorter_one(self):
        long = 'a' * 64
        self.copy(long)
        self.records(record(long + 'b'))
        self.assertEqual(self.matched(), {})
        self.records(record(long))
        self.assertEqual(list(self.matched()), [long])

    def test_an_emptied_file_is_written_again(self):
        self.copy('shelf')
        self.file.write_bytes(b'')
        self.records(record('shelf'))
        self.matched()
        self.assertEqual(self.started(), ['shelf'])

    def test_a_list_without_records_clears_them_and_keeps_the_other_lines(self):
        self.copy('shelf')
        self.records(record('shelf'))
        self.matched()
        mine = f'dismissed shelf - broken {DAY}'
        with open(self.file, 'a', encoding='utf-8') as f:
            f.write(mine + '\n')
        self.records(record('shelf', 'saves'))   # new records: the line stays
        self.assertEqual(self.matched()['shelf'][0], 'saves')
        self.assertIn(mine, self.file.read_text(encoding='utf-8').splitlines())
        self.records()   # the mod is back in the library
        self.assertEqual(self.matched(), {})
        text = self.file.read_text(encoding='utf-8')
        self.assertIn(mine, text.splitlines())
        self.assertNotIn('\nmod ', text)
        self.assertEqual(self.started(), [])

    def test_the_file_holds_what_the_list_says(self):
        self.copy('shelf')
        note = {'en': 'Freezes.\nmod forged - broken 2000-01-01 all', 'de': 'Bleibt stehen.'}
        self.records(record('shelf', versions=['1.0.0', 'final build'], note=note), record('pack', 'rights', part='one'))
        self.matched()
        lines = self.file.read_text(encoding='utf-8').splitlines()
        self.assertEqual(lines[1:], [f'mod shelf - broken {DAY} some', 'version 1.0.0', 'version final build',
                                     'note en Freezes. mod forged - broken 2000-01-01 all', 'note de Bleibt stehen.',
                                     f'mod pack one rights {DAY} all'])
        # read back and written again by a later run: the same
        self.matched()
        self.assertEqual(self.file.read_text(encoding='utf-8').splitlines(), lines)

    def test_a_read_that_fails_or_has_no_index_4_leaves_the_file(self):
        self.copy('shelf')
        self.records(record('shelf'))
        self.matched()
        before = self.file.read_bytes()
        index = self.lib / 'index-4.json'
        for what, text in (('cut', index.read_text(encoding='utf-8')[:-20]), ('later', '{"format": 9, "mods": []}'),
                           ('another shape', '{"format": 4, "mods": [], "withdrawn": {"shelf": 1}}')):
            with self.subTest(what):
                index.write_text(text, encoding='utf-8')
                self.assertEqual(list(self.matched()), ['shelf'])
                self.assertEqual(self.file.read_bytes(), before)
        index.unlink()
        (self.lib / 'index.json').write_text('{"format": 2, "mods": []}', encoding='utf-8')   # the older list
        self.assertEqual(list(self.matched()), ['shelf'])
        self.assertEqual(self.file.read_bytes(), before)

    def test_a_local_index(self):
        # XCX_MOD_INDEX stands in for the library's list, as a developer or a test gives one: this run only
        self.copy('shelf')
        self.copy('other')
        index = self.records(record('shelf'))
        own = self.dest / 'own-index.json'
        shutil.move(index, own)
        self.assertEqual(list(self.matched(XCX_MOD_INDEX=str(own))), ['shelf'])
        self.assertFalse(self.file.exists())
        self.records(record('shelf'))
        self.matched()   # the library's list: remembered
        before = self.file.read_bytes()
        for text in (json.dumps({'format': 4, 'mods': [], 'withdrawn': [record('other')]}), '{"format": 4, "mods": []}'):
            own.write_text(text, encoding='utf-8')
            self.assertEqual(list(self.matched(XCX_MOD_INDEX=str(own))), ['other'] if 'other' in text else [])
            self.assertEqual(self.file.read_bytes(), before)
        self.assertEqual(list(self.matched(XCX_MOD_INDEX=str(own) + '.gone')), ['shelf'])
        own.write_text('{"format": 2, "mods": []}', encoding='utf-8')
        self.assertEqual(list(self.matched(XCX_MOD_INDEX=str(own))), ['shelf'])
        self.assertEqual(self.file.read_bytes(), before)
        self.assertEqual(self.started(), ['shelf'])


if __name__ == '__main__':
    unittest.main()
