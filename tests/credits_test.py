"""The credits (tools/credits.py, runtime/credits.c): every setting row has a credit line, every credit line names a real row, value and
person, and docs/credits.md and the README's People section match runtime/credits.inc. Then the same checks on small made-up row files,
so each problem is reported. No game files.

    python tests/credits_test.py
"""
import os
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import credits  # noqa: E402

PEOPLE = '''CREDIT_COLLABORATOR("alice")
    CREDIT_TOPIC("Picture")
    CREDIT_ITEM("0.1.0", "The things alice built.")
    CREDIT_EARLIER("0.1.0 to 0.2.0", "A thing of before.", "Another thing took over.")

CREDIT_CONTRIBUTOR("bob")
    CREDIT_TOPIC("Sound")
    CREDIT_ITEM("0.2.0", "The things bob built.")

CREDIT_PROJECT("Some Recomp", "its authors", "Where it began.")
'''
def entry(name, shown=None):
    """A contributor's entry for credits.inc."""
    who = f'CREDIT_CONTRIBUTOR_AS("{name}", "{shown}")' if shown is not None else f'CREDIT_CONTRIBUTOR("{name}")'
    return f'{who}\n    CREDIT_TOPIC("T")\n    CREDIT_ITEM("0.1.0", "What "\n                "{name} built.")\n'


ROWS = '''// a made-up row file
CFG_ROW("MODE", "game", "off", "off|one|two|both", RESTART)
CFG_CREDIT("MODE", NULL, "alice", NULL)
CFG_CREDIT("MODE", "one", "alice|bob", "Some Recomp")
CFG_CREDIT_PARTS("MODE", "both", "one|two")
CFG_ROW("LEVEL", "game", "5", "0..10", LIVE)
CFG_CREDIT("LEVEL", NULL, "bob", NULL)
'''


# The made-up rows tests/credits_check.c reads (through a cfg_rows_list.h of the test's own).
CHECK_ROWS = '''CFG_ROW("ONE", "g", "0", "0|1", LIVE)
CFG_CREDIT("ONE", NULL, "alice", NULL)
CFG_ROW("THREE", "g", "0", "0|1", LIVE)
CFG_CREDIT("THREE", NULL, "alice|bob|carol", "Some Recomp")
CFG_ROW("NONE", "g", "0", "0|1", LIVE)
CFG_ROW("MODE", "g", "off", "off|one|two|both|none", LIVE)
CFG_CREDIT("MODE", NULL, "alice", NULL)
CFG_CREDIT("MODE", "one", "bob", NULL)
CFG_CREDIT_PARTS("MODE", "both", "one|two")
CFG_CREDIT_PARTS("MODE", "none", "two")
'''


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang'), as in tests/mods_manager_test.py
    given = os.environ.get('XCX_CLANG')
    found = (shutil.which(given) if given else None) or given or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and (Path(found).is_file() or shutil.which(found)) else None


class CCheck(unittest.TestCase):
    def test_credits_c(self):
        cc = clang()
        if not cc:
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')
        work = ROOT / 'build' / 'test' / 'credits'
        work.mkdir(parents=True, exist_ok=True)
        (work / 'rows.inc').write_text(CHECK_ROWS, encoding='utf-8')
        (work / 'cfg_rows_list.h').write_text('#include "rows.inc"\n', encoding='utf-8')
        exe = work / ('credits_check.exe' if os.name == 'nt' else 'credits_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        for opt in ('-O0', '-O2'):
            subprocess.run([cc, opt, '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-c23-extensions',
                            '-I', str(work), '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / 'credits_check.c'),
                            '-o', str(exe)], check=True, env=env)
            r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


class Repo(unittest.TestCase):
    def test_release_report(self):
        p = credits.people(self.inc_of(PEOPLE + entry('carol')))
        changes = [(5, 'Graphics', ['- A thing (#5, by alice and bob)', '- Another (#5, #2, by bob)']), (6, 'Internal', ['- Hidden (#6, by carol)']),
                   (7, 'Mods', ['- No name (#7)'])]
        got = credits.release_report('0.2.0', changes, p, {'0.1.0'})
        self.assertEqual(got, ['No item of 0.2.0 yet:', 'alice: 1 change(s), no item', '    #5 A thing', '',
                               'No item, and only Documentation or Internal changes:', 'carol: #6 Hidden', '',
                               'Have items of 0.2.0; does each still cover it?', 'bob: 2 change(s), 1 item(s)'])
        got = credits.release_report('0.3.0', [], p, {'0.1.0'})   # bob's item and the end of alice's earlier work: 0.2.0 never was
        self.assertEqual([line.split(':')[0] for line in got[2:]], ['No such release', 'alice', 'bob'])
        self.assertIn('not checked', credits.release_report('0.3.0', [], p, set())[-1])

    def inc_of(self, text):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        path = Path(tmp.name) / 'credits.inc'
        path.write_text(text, encoding='utf-8')
        return path

    def test_repository(self):
        self.assertEqual(credits.problems(), [])

    def test_online_mode(self):
        # Online mode: the row, Simulated and Co-op are credited here (a co-op add-on's own credit wins over Co-op's
        # line, online_route.c); Hybrid as its parts.
        lines = {(k, v): (kind, by, extra) for _, _, kind, k, v, by, extra in credits.cfg_rows.credits()}
        self.assertIn(('ONLINE_MODE', None), lines)
        self.assertEqual(lines[('ONLINE_MODE', 'coop')][1], 'm90403|WarpedEdge|TechnoOerba')
        self.assertEqual(lines[('ONLINE_MODE', 'hybrid')], ('CREDIT_PARTS', None, 'coop|simulated'))


class Made(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp())
        (self.dir / 'runtime' / 'cfg_rows').mkdir(parents=True)
        (self.dir / 'runtime' / 'credits.inc').write_text(PEOPLE, encoding='utf-8')
        self.rows(ROWS)
        self.pages()

    def tearDown(self):
        shutil.rmtree(self.dir, ignore_errors=True)

    def pages(self):
        p = credits.people(self.inc())
        (self.dir / 'README.md').write_text('# x\n\n' + credits.section(p) + '\n', encoding='utf-8')
        (self.dir / 'credits.md').write_text(credits.page(p), encoding='utf-8')
        return p

    def inc(self):
        return self.dir / 'runtime' / 'credits.inc'

    def rows(self, text, name='a.inc'):
        (self.dir / 'runtime' / 'cfg_rows' / name).write_text(text, encoding='utf-8')

    def found(self):
        return credits.problems(self.dir / 'runtime', self.dir / 'README.md', self.inc(), self.dir / 'changelog', self.dir / 'credits.md')

    def entry(self, text, name='7.md'):
        (self.dir / 'changelog').mkdir(exist_ok=True)
        (self.dir / 'changelog' / name).write_text('area: Graphics\n' + text + '\n', encoding='utf-8')

    def test_clean(self):
        self.assertEqual(self.found(), [])

    def test_row_without_credit(self):
        self.rows(ROWS + 'CFG_ROW("NEW", "game", "0", "0|1", LIVE)\n')
        self.assertTrue(any('NEW has no credit line' in p for p in self.found()))

    def test_test_rows_need_none(self):
        self.rows('CFG_ROW("TEST_THING", NULL, "0", "0|1", LIVE)\n', 'test_x.inc')
        self.assertEqual(self.found(), [])

    def test_unknown_person(self):
        self.rows(ROWS.replace('"bob", NULL)', '"carol", NULL)'))
        self.assertTrue(any('"carol" is not a collaborator or contributor' in p for p in self.found()))

    def test_unknown_value(self):
        self.rows(ROWS.replace('"MODE", "one", "alice|bob"', '"MODE", "three", "alice|bob"'))
        self.assertTrue(any('has no value "three"' in p for p in self.found()))

    def test_bad_part(self):
        self.rows(ROWS.replace('"one|two")', '"one|both")'))
        self.assertTrue(any('part "both" is not another value' in p for p in self.found()))

    def test_credited_twice(self):
        self.rows(ROWS + 'CFG_CREDIT("MODE", NULL, "bob", NULL)\n')
        self.assertTrue(any('MODE is credited twice' in p for p in self.found()))

    def test_people(self):
        # a long text goes on as adjacent C strings, as the compiler joins them
        self.inc().write_text(PEOPLE.replace('"The things bob built."', '"The things "\n            "bob built."'), encoding='utf-8')
        p = credits.people(self.inc())
        self.assertEqual(p['DID'], {
            'alice': [('TOPIC', 'Picture'), ('ITEM', '0.1.0', 'The things alice built.'),
                      ('EARLIER', '0.1.0 to 0.2.0', 'A thing of before.', 'Another thing took over.')],
            'bob': [('TOPIC', 'Sound'), ('ITEM', '0.2.0', 'The things bob built.')]})
        self.assertEqual(p['PROJECT'], [('Some Recomp', 'its authors', 'Where it began.')])
        self.assertEqual(self.found(), [])

    def test_page(self):
        text = credits.page(credits.people(self.inc()))
        self.assertIn('### [alice](https://github.com/alice)\n\n**Picture**\n\n- The things alice built. *(0.1.0)*\n\n'
                      '**Earlier work**\n\n- A thing of before. *(0.1.0 to 0.2.0)* Another thing took over.\n', text)
        self.assertIn('- **Some Recomp** by its authors: Where it began.', text)

    def test_what_is_under_a_person(self):
        item = '    CREDIT_ITEM("0.2.0", "The things bob built.")\n'
        topic = '    CREDIT_TOPIC("Sound")\n'
        earlier = '    CREDIT_EARLIER("From 0.1.0", "Old.", "New.")\n'
        for was, now, want in (
                (topic + item, '', 'nothing they did'),
                (item, '', 'without a CREDIT_ITEM'),
                (topic, '', 'is not under a CREDIT_TOPIC'),
                (topic + item, earlier + topic + item, 'earlier work goes last'),
                ('"0.2.0", "The things bob', '"soon", "The things bob', 'is not a release like'),
                ('bob built.")', 'bob built")', 'does not end with a period'),
                (item, item + earlier.replace('From 0.1.0', 'long ago'), 'is not "0.1.6 to 0.2.1"')):
            self.assertEqual(PEOPLE.count(was), 1)
            self.inc().write_text(PEOPLE.replace(was, now), encoding='utf-8')
            self.pages()
            self.assertTrue(any('bob: ' in p and want in p for p in self.found()), (want, self.found()))

    def test_sorted(self):
        # the most commits first, each with all that is under them; equal and uncounted ones keep their order, the rest of
        # the file too
        def text(*names):
            return head + '\n'.join(entry(n, 'Davey' if n == 'dave' else None) for n in names) + tail
        head, tail = PEOPLE[:PEOPLE.index('CREDIT_CONTRIBUTOR')], '\nCREDIT_PROJECT("Some Recomp", "its authors", "Where.")\n'
        count = credits.commits([{'login': 'Dave', 'contributions': 9}, {'login': 'alice', 'contributions': 50},
                                 {'name': 'Silent', 'contributions': 4}, {'name': 'who', 'contributions': 99}])
        self.assertEqual(count, {'dave': 9, 'alice': 50, 's-ilent': 4})
        self.assertEqual(credits.sorted_inc(text('bob', 'carol', 's-ilent', 'dave'), count), text('dave', 's-ilent', 'bob', 'carol'))
        self.assertEqual(credits.sorted_inc(head + tail, count), head + tail)
        self.assertEqual(credits.sorted_inc(credits.INC.read_text(encoding='utf-8'), {}), credits.INC.read_text(encoding='utf-8'))
        with self.assertRaises(ValueError):
            credits.sorted_inc(head + entry('bob') + '// a comment\n' + entry('dave'), count)
        with self.assertRaises(ValueError):   # the second item would end up under whoever is last after the sort
            credits.sorted_inc(head + entry('bob') + '\n' + entry('dave') + '// a comment\n    CREDIT_ITEM("0.1.0", "More.")\n' + tail, count)

    def test_shown_name(self):
        # a contributor who goes by another name: both in the README, the GitHub name in row files and the changelog
        def named(shown):
            self.inc().write_text(PEOPLE.replace('CREDIT_CONTRIBUTOR("bob")', f'CREDIT_CONTRIBUTOR_AS("bob", "{shown}")'), encoding='utf-8')
            return self.pages()
        p = named('Bobby')
        self.assertIn('[Bobby](https://github.com/bob)', credits.section(p))
        self.assertIn('### [Bobby](https://github.com/bob)\n\nbob on GitHub\n', credits.page(p))
        self.entry('- A thing (#12, by bob)')
        self.assertEqual(self.found(), [])
        self.entry('- A thing (#12, by Bobby)')
        self.assertTrue(any(p.endswith('use their GitHub name, bob') for p in self.found()))
        self.rows(ROWS.replace('"bob", NULL)', '"Bobby", NULL)'))
        self.assertEqual(sum(p.endswith('use their GitHub name, bob') for p in self.found()), 2)
        self.rows(ROWS)
        self.entry('- A thing (#12, by bob)')
        for bad in ('', 'a|b', 'x' * 40):
            named(bad)
            self.assertTrue(any('the name bob goes by' in p for p in self.found()), bad)

    def test_shown_names_too_long_together(self):
        people = [f'p{i}' for i in range(5)]
        self.inc().write_text(PEOPLE + ''.join(entry(n, n * 15) for n in people),
                              encoding='utf-8')
        self.rows(ROWS.replace('"MODE", NULL, "alice", NULL', f'"MODE", NULL, "{"|".join(people)}", NULL'))
        self.assertTrue(any('go by are over 127 bytes' in p for p in self.found()))

    def test_listed_twice(self):
        self.inc().write_text(PEOPLE + entry('bob', 'Bobby'), encoding='utf-8')
        self.assertTrue(any('bob is listed twice' in p for p in self.found()))

    def test_changelog_names(self):
        # every name a changelog entry credits is a collaborator or contributor; issues, several names, the README skipped
        self.entry('- A thing (#12, by alice, bob and carol)')
        (self.dir / 'changelog' / 'README.md').write_text('- like this (by nobody)\n', encoding='utf-8')
        self.entry('- Another (#8, by bob)', '8.md')
        self.entry('- Fixed (by the way) in the middle, not credited', '9.md')
        self.entry('- With the report it answers (#10, #3, #4, by alice, bob, and dave)', '10.md')
        self.assertEqual(self.found(), [f'changelog/{where}: "{name}" built this but is not a collaborator or '
                                        'contributor in runtime/credits.inc: add a CREDIT_CONTRIBUTOR entry for them'
                                        for where, name in (('10.md:2', 'dave'), ('7.md:2', 'carol'))])

    def test_bad_entries(self):
        # an entry that never closes, and a string line on its own, are refused like any other stray line
        for text in ('CREDIT_CONTRIBUTOR("carol"\n', '"a string alone"\n', 'CREDIT_CONTRIBUTOR("carol", "one field too many")\n',
                     'CREDIT_TOPIC("under a project")\n'):
            self.inc().write_text(PEOPLE + text, encoding='utf-8')
            with self.assertRaises(ValueError):
                credits.people(self.inc())

    def test_name_limits(self):
        for by in ('alice|', 'x' * 40, '|'.join(['alice'] * 17)):
            self.rows(ROWS.replace('"MODE", NULL, "alice", NULL', f'"MODE", NULL, "{by}", NULL'))
            self.assertTrue(any('at most 16 names' in p for p in self.found()), by)

    def test_credit_without_row(self):
        self.rows(ROWS + 'CFG_CREDIT("GONE", NULL, "alice", NULL)\n')
        self.assertTrue(any('GONE, which has no CFG_ROW' in p for p in self.found()))

    def test_pages_out_of_date(self):
        self.inc().write_text(PEOPLE + entry('carol'), encoding='utf-8')
        self.assertTrue(any('People section differs' in p for p in self.found()))
        self.assertTrue(any('docs/credits.md differs' in p for p in self.found()))
        self.pages()
        self.assertEqual(self.found(), [])

    def test_row_error_names_the_line(self):
        bad = 'CFG_ROW("X", "game", NULL, "0|1", LIVE)'
        self.rows(ROWS + bad + '\n')
        with self.assertRaises(credits.cfg_rows.RowError) as e:
            credits.cfg_rows.rows(self.dir / 'runtime')
        self.assertIn(bad, str(e.exception))

    def test_bad_people_line(self):
        self.inc().write_text(PEOPLE + 'CREDIT_SOMEONE("x", "y")\n', encoding='utf-8')
        with self.assertRaises(ValueError):
            self.found()


if __name__ == '__main__':
    unittest.main()
