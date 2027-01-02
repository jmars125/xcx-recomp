"""What mods can ask of the game (tools/data/mod-capabilities.json): the list keeps the rules for the life of a name, the table for
mod authors is made from it and current, and it has the install ways of the code. The capabilities, features and builders are held to a
compiled program in tests/mod_check_test.py.

    python tests/mod_capabilities_test.py -v
"""
import copy
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tools')]
import mod_capabilities as mc   # noqa: E402
from installer import mods   # noqa: E402

LIST = mc.parse(mc.SOURCE.read_text(encoding='utf-8'))
NEW = {'name': 'new', 'kind': 'capability', 'since': '0.4.0', 'what': 'New.', 'docs': 'docs/a.md'}
TOLD = {'in': '0.5.0', 'gone': '0.6.0', 'use': ['new'], 'guide': 'docs/mods/moving.md'}
OLD = {'name': 'old', 'kind': 'capability', 'since': '0.3.0', 'what': 'Old.', 'docs': 'docs/a.md'}


def made(*entries):
    return {'format': 1, 'names': copy.deepcopy(list(entries))}


def wrong(*entries):
    return mc.problems(made(*entries), exists=lambda path: path in ('docs/a.md', 'docs/mods/moving.md'))


def names_of(kind):
    return {e['name'] for e in LIST['names'] if e['kind'] == kind and 'removed' not in e}


class TheList(unittest.TestCase):
    def test_it_is_right_and_the_table_current(self):
        r = subprocess.run([sys.executable, str(ROOT / 'tools/mod_capabilities.py'), '--check'], capture_output=True, text=True)
        self.assertEqual(r.returncode, 0, r.stderr)

    def test_install_ways(self):   # tests/mods_manager_test.py holds the game's number to Setup's
        self.assertEqual(names_of('install'), {f'install-{n}' for n in range(1, mods.INSTALL_WAYS + 1)})

    def test_no_name_is_lost(self):
        """Against the lists of the releases this branch contains."""
        self.assertEqual(mc.kept_problems(LIST, mc.released()), [])


class TheLifeOfAName(unittest.TestCase):
    def refused(self, why, *entries):
        said = wrong(*entries)
        self.assertEqual(len(said), 1, said)
        self.assertIn(why, said[0])

    def test_good_ones(self):
        for entry in (OLD, {**OLD, 'since': None}, {**OLD, 'deprecated': TOLD}, {**OLD, 'deprecated': {**TOLD, 'in': None}},
                      {**OLD, 'deprecated': {**TOLD, 'in': '0.5.2', 'gone': '1.0.0'}},
                      {**OLD, 'deprecated': TOLD, 'removed': None}, {**OLD, 'deprecated': TOLD, 'removed': '0.6.0'}, {**OLD, 'deprecated': TOLD, 'removed': '0.10.0'},
                      {**OLD, 'removed': '0.3.1', 'urgent': 'It damaged saves.'}, {**OLD, 'removed': None, 'urgent': 'It damaged saves.'},
                      {**OLD, 'deprecated': TOLD, 'removed': '0.5.1', 'urgent': 'It damaged saves.'}):
            with self.subTest(entry):
                self.assertEqual(wrong(entry, NEW), [])
        self.assertEqual(wrong(OLD, {**OLD, 'kind': 'feature'}), [])   # a name is one of its kind
        self.assertEqual(wrong({**OLD, 'deprecated': TOLD, 'removed': '0.6.0'}, {**NEW, 'deprecated': {**TOLD, 'in': '0.7.0', 'gone': '0.8.0', 'use': ['newer']}},
                               {**NEW, 'name': 'newer'}), [])   # what replaced a removed one may go too

    def test_an_entry(self):
        for why, change in (('has no what', {'what': ...}), ('nobody reads: sinse', {'sinse': '0.3.0'}), ('kind is one of', {'kind': 'thing'}), ('a name is a-z', {'name': 'Old'}),
                            ('one line', {'what': 'a | b'}), ('names no page', {'docs': 'docs/none.md'}), ('names no page', {'docs': 'README.md'}),
                            ('first full release', {'since': '0.3'}), ('first full release', {'since': '0.3.0-rc1'}), ('first full release', {'since': 0.3})):
            with self.subTest(change):
                self.refused(why, {k: v for k, v in {**OLD, **change}.items() if v is not ...})
        self.refused('there twice', OLD, OLD)
        self.refused('there twice', {**OLD, 'deprecated': TOLD, 'removed': '0.6.0'}, NEW, {**OLD, 'since': '0.7.0'})   # a removed name doesn't come back
        for data in ({'format': 2, 'names': []}, {'format': 1}, {'format': 1, 'names': ['old']}, []):
            self.assertEqual(len(mc.problems(data)), 1)
        with self.assertRaises(mc.Wrong):
            mc.parse('{"format": 1, "format": 1}')

    def test_a_feature_or_build_has_a_capability(self):
        for kind in 'feature', 'build':
            own = {**NEW, 'kind': kind}
            for entry, *others in ((own, NEW), ({**own, 'since': None}, NEW), ({**own, 'since': None}, {**NEW, 'since': None}), (own, {**NEW, 'since': '0.3.0'}),
                                   ({**own, 'since': '0.3.0', 'name': sorted(mc.ALONE[kind])[0]},), ({**own, 'removed': '0.4.1', 'urgent': 'A hole.'},),
                                   ({**own, 'removed': '0.4.1', 'urgent': 'A hole.'}, {**NEW, 'removed': '0.4.1', 'urgent': 'A hole.'})):
                with self.subTest(entry, others=others):
                    self.assertEqual(wrong(entry, *others), [])
            for entry, *others in ((own,), ({**own, 'since': None},), ({**own, 'since': '0.3.0'},), ({**own, 'since': None}, OLD), (own, {**NEW, 'since': None}), (own, {**NEW, 'since': '0.5.0'}),
                                   (own, {**NEW, 'kind': 'install'}), (own, {**NEW, 'removed': '0.4.1', 'urgent': 'A hole.'})):
                with self.subTest(entry, others=others):
                    self.refused('needs a capability of the same name', entry, *others)
            self.refused('would load and do nothing', {**own, 'removed': '0.4.1', 'urgent': 'A hole.'}, NEW)

    def test_deprecated_needs_a_way_on(self):
        for why, change in (('deprecated has in, gone', {'guide': ...}), ('deprecated has in, gone', {'use': ...}), ('what takes its place', {'use': []}), ('what takes its place', {'use': 'new'}),
                            ('not in the list', {'use': ['nope']}), ('not in the list', {'use': ['old']}),
                            ('guide names no page', {'guide': 'docs/mods/none.md'}), ('guide names no page', {'guide': None}),
                            ('comes before since', {'in': '0.2.0'}), ('in is the first release', {'in': 'soon'}), ('a later minor than 0.5.0', {'gone': '0.5.0'}),
                            ('a minor like', {'gone': '0.6.1'}), ('a minor like', {'gone': None})):
            with self.subTest(change):
                new = NEW if change.get('in') != '0.2.0' else {**NEW, 'since': '0.1.0'}
                self.refused(why, {**OLD, 'deprecated': {k: v for k, v in {**TOLD, **change}.items() if v is not ...}}, new)
        hole, newer = {**NEW, 'removed': '0.5.1', 'urgent': 'A hole.'}, {**NEW, 'name': 'newer', 'since': None}
        self.refused('new, which is deprecated or removed itself', {**OLD, 'deprecated': {**TOLD, 'in': None, 'use': ['new', 'newer']}}, hole, newer)
        self.refused('add what authors use now', {**OLD, 'deprecated': TOLD}, hole)
        for use in ['new', 'newer'], ['newer']:   # authors were told, then what they were to use went
            self.assertEqual(wrong({**OLD, 'deprecated': {**TOLD, 'use': use}}, hole, newer), [])
        self.refused('take the entry out', {**OLD, 'since': None, 'deprecated': TOLD}, NEW)
        self.refused('deprecated has', {**OLD, 'deprecated': None}, NEW)

    def test_removed_needs_notice(self):
        for why, change in (('removed without notice', {'removed': '0.6.0'}), ('removed without notice', {'removed': None}),
                            ('before a release said', {'removed': None, 'deprecated': {**TOLD, 'in': None}}),
                            ('told 0.6.0 at the earliest', {'removed': '0.5.0', 'deprecated': TOLD}), ('not a patch', {'removed': '0.6.1', 'deprecated': TOLD}),
                            ('told 0.7.0 at the earliest', {'removed': '0.6.0', 'deprecated': {**TOLD, 'gone': '0.7.0'}}),
                            ('removed is the release', {'removed': True, 'deprecated': TOLD}), ('comes after since', {'removed': '0.3.0', 'urgent': 'A hole.'}),
                            ('in words', {'removed': '0.3.1', 'urgent': ' '}), ('one line', {'removed': '0.3.1', 'urgent': 'a | b'}), ('for a name that is removed', {'urgent': 'A hole.'})):
            with self.subTest(change):
                said = wrong({**OLD, **change}, NEW)
                self.assertIn(why, said[0] if said else '', said)

    def test_what_a_release_promised_is_kept(self):
        told = {**OLD, 'deprecated': {**TOLD, 'gone': '0.9.0'}}
        gone = {**told, 'removed': '0.9.0'}
        def dated(**change):
            return {**OLD, 'deprecated': {**told['deprecated'], **change}}
        def kept(now, **lists):
            return ' '.join(mc.kept_problems(made(*now), [(v[1:].replace('_', '.'), made(*was)) for v, was in lists.items()]))
        for now, lists in (((OLD, NEW), {'v0_3_0': (OLD,)}), ((gone,), {'v0_5_0': (told,)}), ((OLD,), {'v0_5_0': (told,)}), ((gone,), {'v0_9_0': (gone,)}), ((told,), {'v0_4_0': (OLD,)}),
                           ((dated(gone='0.10.0'),), {'v0_5_0': (told,)}), ((dated(**{'in': None}),), {'v0_5_0': (told,)}),
                           ((dated(**{'in': '0.6.0'}),), {'v0_4_0': (OLD,)}),   # a release that is being prepared, with no tag yet
                           ((dated(**{'in': None}),), {'v0_5_0': (told,), 'v0_6_0': (OLD,)}),   # withdrawn, then said again
                           (({**told, 'removed': None, 'urgent': 'A hole.'},), {'v0_5_0': (told,)}),
                           # a patch and the next minor each filled in their own number: the earlier one is right
                           (({**NEW, 'since': '0.4.1'},), {'v0_5_0': ({**NEW, 'since': '0.5.0'},), 'v0_4_1': ({**NEW, 'since': '0.4.1'},)}),
                           (({**OLD, 'removed': '0.4.1', 'urgent': 'A hole.'},), {'v0_4_0': (OLD,), 'v0_4_1': ({**OLD, 'removed': '0.4.1', 'urgent': 'A hole.'},), 'v0_5_0': ({**OLD, 'removed': '0.5.0', 'urgent': 'A hole.'},)})):
            with self.subTest(now=now, lists=lists):
                self.assertEqual(kept(now, **lists), '')
        for why, now, lists in (('stays for good', (NEW,), {'v0_3_0': (OLD,)}), ('since is 0.3.0', ({**OLD, 'since': '0.4.0'},), {'v0_3_0': (OLD,)}),
                                ('since is 0.4.1', ({**NEW, 'since': '0.5.0'},), {'v0_4_1': ({**NEW, 'since': '0.4.1'},), 'v0_5_0': ({**NEW, 'since': '0.5.0'},)}),
                                ('never comes back', (OLD,), {'v0_9_0': (gone,)}), ('told 0.9.0 at the earliest', (dated(gone='0.6.0'),), {'v0_5_0': (told,)}),
                                ('told 0.9.0 at the earliest', ({**dated(gone='0.6.0'), 'removed': None},), {'v0_5_0': (told,)}),
                                ('no release says so', (dated(**{'in': '0.4.1'}),), {'v0_3_0': (OLD,), 'v0_5_0': (told,)}),
                                # withdrawn in 0.6.0, then put back as it was; and a number between two releases
                                ('not in the list of 0.6.0', (told,), {'v0_5_0': (told,), 'v0_6_0': (OLD,)}), ('no release says so', (dated(**{'in': '0.5.5'}),), {'v0_5_0': (told,), 'v0_6_0': (told,)}),
                                # a number copied from the entry beside it, which that release never gave
                                ('deprecated.in is 0.5.0, and not in the list of 0.5.0', (told,), {'v0_5_0': (OLD,)}), ('since is 0.4.0, and no release', (OLD, NEW), {'v0_4_0': (OLD,)}),
                                ('since is 0.3.0, and no release', (OLD, {**NEW, 'since': '0.3.0'}), {'v0_4_0': (OLD,)}),   # older than the first list
                                ('since is 0.4.5, and no release', (OLD, {**NEW, 'since': '0.4.5'}), {'v0_4_0': (OLD,), 'v0_5_0': (OLD,)}),
                                ('removed is 0.9.0, and no release', (gone,), {'v0_9_0': (told,)})):
            with self.subTest(why):
                self.assertIn(why, kept(now, **lists))

    @unittest.skipUnless(shutil.which('git'), 'needs git')
    def test_released_reads_the_tags(self):
        with tempfile.TemporaryDirectory() as tmp:
            def git(*args):
                subprocess.run(['git', '-C', tmp, '-c', 'user.name=t', '-c', 'user.email=t@example.invalid', '-c', 'commit.gpgsign=false', '-c', 'tag.gpgsign=false', *args], check=True, capture_output=True, env=mc.git_env())
            self.assertEqual(mc.released(tmp), [])
            git('init', '-q', '-b', 'main')
            path = Path(tmp) / mc.SOURCE.relative_to(ROOT)
            path.parent.mkdir(parents=True)
            git('commit', '-q', '--allow-empty', '-m', '0'), git('tag', 'v0.2.0')   # before there was a list
            path.write_text(mc.text_of(made(OLD)), encoding='utf-8')
            git('add', '.'), git('commit', '-q', '-m', '1'), git('tag', 'v0.3.0'), git('tag', 'test-0.3.0-rc1'), git('tag', 'v0.3.0-rc1')
            git('switch', '-q', '-c', 'other'), git('commit', '-q', '--allow-empty', '-m', '2'), git('tag', 'v0.4.0'), git('switch', '-q', 'main')
            self.assertEqual(mc.released(tmp), [('0.3.0', made(OLD))])
            with mock.patch.dict(os.environ, {'GIT_DIR': str(Path(tmp) / 'none')}):   # as in a rebase's --exec
                self.assertEqual(mc.released(tmp), [('0.3.0', made(OLD))])
            for text in '{', '{"format": 1}':
                path.write_text(text, encoding='utf-8')
                git('commit', '-q', '-a', '-m', '3'), git('tag', '-f', 'v0.3.1')
                with self.subTest(text), self.assertRaisesRegex(mc.Wrong, 'the list of v0.3.1'):
                    mc.released(tmp)
            (Path(tmp) / '.git' / 'HEAD').write_text('broken', encoding='utf-8')   # git refuses: that isn't "no releases yet"
            with self.assertRaisesRegex(mc.Wrong, "git can't say"):
                mc.released(tmp)


class ARelease(unittest.TestCase):
    REAL = {'docs': 'docs/mod-state.md'}   # release() looks for the pages themselves

    def test_it_fills_in_every_null(self):
        here = made({**OLD, **self.REAL, 'deprecated': {**TOLD, 'in': None, 'guide': 'docs/mod-state.md'}}, {**NEW, **self.REAL, 'since': None},
                    {**OLD, **self.REAL, 'name': 'gone', 'deprecated': {**TOLD, 'in': '0.4.0', 'gone': '0.5.0', 'guide': 'docs/mod-state.md'}, 'removed': None})
        before = copy.deepcopy(here)
        out, news = mc.release(here, '0.5.0')
        self.assertEqual(here, before)
        self.assertNotIn('null', json.dumps(out))
        self.assertEqual((out['names'][0]['deprecated']['in'], out['names'][1]['since'], out['names'][2]['removed']), ('0.5.0',) * 3)
        self.assertEqual(news, ['New for mods in 0.5.0: new.', 'Deprecated for mods in 0.5.0: old.', 'Removed for mods in 0.5.0: gone.'])

    def test_it_refuses_what_it_cannot_keep(self):
        late = {**OLD, **self.REAL, 'deprecated': {**TOLD, 'in': None, 'guide': 'docs/mod-state.md'}}   # gone: 0.6.0
        for version, entry, why in (('0.6.0', late, 'a later minor than 0.6.0'), ('0.4.0', {**OLD, **self.REAL, 'since': '0.5.0'}, 'Write null'),
                                    ('0.6.1', {**late, 'deprecated': {**late['deprecated'], 'in': '0.5.0'}, 'removed': None}, 'not a patch')):
            with self.subTest(version), self.assertRaisesRegex(mc.Wrong, why):
                mc.release(made(entry, {**NEW, **self.REAL}), version)

    def test_it_tells_what_may_go(self):
        told = {**OLD, **self.REAL, 'deprecated': {**TOLD, 'guide': 'docs/mod-state.md'}}
        self.assertEqual(mc.release(made(told, {**NEW, **self.REAL}), '0.6.0')[1], ['Deprecated, and past the release they were to stay until: old.'])

    def test_a_removal_waits_for_its_release(self):
        told = {**OLD, **self.REAL, 'deprecated': {**TOLD, 'gone': '0.9.0', 'guide': 'docs/mod-state.md'}, 'removed': None}
        new = {**NEW, **self.REAL}
        with self.assertRaisesRegex(mc.Wrong, 'told 0.9.0 at the earliest'):
            mc.release(made(told, new), '0.8.0')
        self.assertEqual(mc.release(made(told, new), '0.9.0')[0]['names'][0]['removed'], '0.9.0')
        for version in '0.5.1', '0.8.0':   # what can't wait goes in a patch too
            self.assertEqual(mc.release(made({**told, 'urgent': 'A hole.'}, new), version)[0]['names'][0]['removed'], version)

    def next_releases(self, version, known, gone=()):
        """What the list may go out with next: version's own release while it is a candidate, else the next minor, the one after when that
        one's branch is cut already, or the next major when a removal waits for it (gone: the releases that removals wait for)."""
        own, *candidate = re.split('[-+]', version)
        top = max(mc.number(v) for v in [*known, own])
        return ([own] if candidate else []) + [f'{top[0]}.{top[1] + 1}.0', f'{top[0]}.{top[1] + 2}.0'] + [v for v in [f'{top[0] + 1}.0.0'] if v in gone]

    def test_the_next_releases(self):
        self.assertEqual(self.next_releases('0.2.1', ['0.3.0'], ['0.9.0']), ['0.4.0', '0.5.0'])
        self.assertEqual(self.next_releases('0.5.0-rc2', ['0.4.1'], ['1.0.0']), ['0.5.0', '0.6.0', '0.7.0', '1.0.0'])

    def test_the_real_list(self):
        """As one of the next releases would write it: nothing is left open, and one line for each name that changes."""
        known = [v for e in LIST['names'] for v in (e['since'], e.get('removed'), (e.get('deprecated') or {}).get('in')) if v]
        gone = [e['deprecated']['gone'] for e in LIST['names'] if 'deprecated' in e and 'removed' in e and not e['removed']]
        said = []
        for version in self.next_releases((ROOT / 'VERSION').read_text(encoding='utf-8').strip(), known + [v for v, _ in mc.released()], gone):
            try:
                out, _ = mc.release(LIST, version)
                break
            except mc.Wrong as e:
                said.append(f'{version}: {e}')
        else:
            self.fail('none of the next releases can go out with this list:\n' + '\n'.join(said))
        self.assertNotIn(': null', mc.text_of({**out, 'about': ''}))
        self.assertEqual(len(mc.text_of(out).splitlines()), len(LIST['names']) + 2)


class TheTable(unittest.TestCase):
    def test_every_state_of_a_name(self):
        text = mc.table(made({**OLD, 'deprecated': {**TOLD, 'in': None}}, {**NEW, 'since': None}, {**OLD, 'name': 'gone', 'deprecated': TOLD, 'removed': '0.6.0'},
                             {**OLD, 'name': 'hole', 'removed': '0.3.1', 'urgent': 'It damaged saves.'}))
        for line in ('| `old` (capability) | the next release | 0.6.0 at the earliest | `new` | [Guide](mods/moving.md) |', '| [`old`](a.md) | Old. **Deprecated.** | 0.3.0 |',
                     '| [`new`](a.md) | New. | Not released yet |', '| `gone` (capability) | 0.3.0 | 0.6.0 | `new` | [Guide](mods/moving.md) |',
                     '| `hole` (capability) | 0.3.0 | 0.3.1 |  | It damaged saves. |'):
            self.assertIn(line + '\n', text)
        self.assertNotIn('## Deprecated', mc.table(made(OLD)))
        self.assertNotIn('## Removed', mc.table(made(OLD)))


if __name__ == '__main__':
    unittest.main()
