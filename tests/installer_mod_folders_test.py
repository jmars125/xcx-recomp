"""installer/mod_folders.py: our mods' folders put into a game folder's mods/, repaired and replaced; what is somebody
else's stays. On made-up folders, plus the repository's own as a source.

Run: python tests/installer_mod_folders_test.py
"""
import os
import stat
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer import mod_folders  # noqa: E402

INI = 'name = Chain\nbuiltin = 1\ndefault = off\n'


def write(folder, files):
    for rel, text in files.items():
        path = folder / rel
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(text.encode('utf-8'))


def read(folder):
    return {p.relative_to(folder).as_posix(): p.read_bytes().decode('utf-8') for p in sorted(folder.rglob('*')) if p.is_file()}


def link(target, path):
    if os.name == 'nt':
        import _winapi
        _winapi.CreateJunction(str(target), str(path))
    else:
        os.symlink(target, path, target_is_directory=True)


class Folders(unittest.TestCase):
    CHAIN = {'README.md': 'one', 'library.ini': INI, 'mod.json': '{}', 'pictures/1.jpg': 'picture', 'text/en.json': 'en'}

    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.source, self.mods = self.root / 'source', self.root / 'game' / 'mods'
        write(self.source / 'chain', self.CHAIN)
        write(self.source / 'ending', {'README.md': 'e', 'library.ini': INI, 'mod.json': '{}', 'files/bdat/a.json': 'a'})
        write(self.source / 'old-way', {'library.ini': INI, 'mod.json': '{}', 'files/b': 'b'})   # no README.md
        self.said = []

    def install(self):
        return mod_folders.install(self.source, self.mods, self.said.append)

    def clean(self):
        self.assertEqual([p.name for p in self.mods.iterdir() if p.name.startswith('.')], [])

    def test_first_install_and_nothing_to_do(self):
        self.assertEqual(self.install(), ['chain', 'ending'])
        self.assertEqual(read(self.mods / 'chain'), self.CHAIN)
        self.assertEqual(set(read(self.mods / 'ending')), {'README.md', 'library.ini', 'mod.json', 'romfs/bdat/a.json'})
        self.assertFalse((self.mods / 'old-way').exists())
        self.clean()
        with mock.patch.object(mod_folders, 'place', side_effect=AssertionError('wrote')):
            self.assertEqual(self.install(), [])

    def test_a_release_folder_is_a_source_too(self):
        self.install()
        other = self.root / 'other' / 'mods'
        self.assertEqual(mod_folders.install(self.mods, other, self.said.append), ['chain', 'ending'])
        self.assertEqual(read(other), read(self.mods))

    def test_repairs(self):
        self.install()
        chain = self.mods / 'chain'

        def damage_ini(text):
            return lambda: (chain / 'library.ini').write_bytes(text)
        for what, damage in {
                'deleted folder': lambda: mod_folders.remove(chain),
                'deleted file': (chain / 'text/en.json').unlink,
                'same size, other bytes': lambda: (chain / 'pictures/1.jpg').write_bytes(b'PICTURE'),
                'a file too many': lambda: write(chain, {'pictures/2.jpg': 'gone since'}),
                'an empty folder too many': lambda: (chain / 'art').mkdir(),
                'library.ini gone': (chain / 'library.ini').unlink,
                'library.ini empty': damage_ini(b''),
                'library.ini zeroed': damage_ini(bytes(40)),
                'everything gone but the folder': lambda: (mod_folders.remove(chain), chain.mkdir())}.items():
            with self.subTest(what):
                damage()
                self.assertEqual(self.install(), ['chain'])
                self.assertEqual(read(chain), self.CHAIN)
                self.assertFalse((chain / 'art').exists())
                self.clean()

    def test_update_removes_what_the_new_version_lacks(self):
        self.install()
        (self.source / 'chain/pictures/1.jpg').unlink()
        write(self.source / 'chain', {'README.md': 'two', 'art/a.png': 'a'})
        self.assertEqual(self.install(), ['chain'])
        self.assertEqual(set(read(self.mods / 'chain')), {'README.md', 'library.ini', 'mod.json', 'text/en.json', 'art/a.png'})
        self.assertFalse((self.mods / 'chain/pictures').exists())

    def test_everything_else_in_mods_stays(self):
        others = {'my-mod/romfs/bdat/x': 'x', 'my-mod/library.ini': 'name = Mine\n', 'romfs-enabled.txt': 'my-mod\n',
                  'copy-of-chain/library.ini': INI, 'builtin-mods.txt': 'classic.enemy-index\n', '.old-chain/a': 'a'}
        write(self.mods, others)
        self.install()
        have = read(self.mods)
        self.assertEqual({k: v for k, v in have.items() if k in others}, others)

    def test_somebody_elses_mod_under_our_id(self):
        for theirs in ({'library.ini': 'name = Theirs\n', 'romfs/bdat/x': 'x'}, {'romfs/bdat/x': 'x', 'mod.json': '{"a": 1}'}):
            with self.subTest(theirs):
                mod_folders.remove(self.mods)
                write(self.mods / 'chain', theirs)
                self.said.clear()
                self.assertEqual(self.install(), ['ending'])
                self.assertEqual(read(self.mods / 'chain'), theirs)
                self.assertTrue(any('mods/chain' in line and 'left as it is' in line for line in self.said), self.said)

    def test_a_file_under_our_id(self):
        write(self.mods, {'chain': 'a file'})
        self.assertEqual(self.install(), ['ending'])
        self.assertEqual((self.mods / 'chain').read_text(), 'a file')

    def test_links_are_not_followed(self):
        outside = self.root / 'outside'
        write(outside, self.CHAIN)
        self.mods.mkdir(parents=True)
        link(outside, self.mods / 'chain')   # the mod's folder is a link: left
        self.assertEqual(self.install(), ['ending'])
        self.assertTrue(mod_folders.is_link(self.mods / 'chain'))
        self.assertEqual(read(outside), self.CHAIN)
        mod_folders.remove(self.mods / 'chain')
        self.assertEqual(read(outside), self.CHAIN)
        self.install()
        link(outside, self.mods / 'chain' / 'art')   # a link inside: gone with the folder, its target whole
        self.assertEqual(self.install(), ['chain'])
        self.assertEqual(read(outside), self.CHAIN)
        self.assertFalse(os.path.lexists(self.mods / 'chain' / 'art'))
        link(outside, self.source / 'ending' / 'pictures')   # a link in the source: not taken along
        self.assertEqual(self.install(), [])
        link(outside, self.source / 'linked')
        self.assertEqual(self.install(), [])

    def test_mods_itself_may_be_a_link(self):
        real = self.root / 'other disk'
        real.mkdir()
        self.mods.parent.mkdir()
        link(real, self.mods)
        self.assertEqual(self.install(), ['chain', 'ending'])
        self.assertEqual(read(real / 'chain'), self.CHAIN)
        self.assertTrue(mod_folders.is_link(self.mods))

    def test_read_only_files(self):
        os.chmod(self.source / 'chain/README.md', stat.S_IREAD)
        self.addCleanup(os.chmod, self.source / 'chain/README.md', stat.S_IREAD | stat.S_IWRITE)
        self.install()
        self.assertTrue(os.access(self.mods / 'chain/README.md', os.W_OK))   # the source's flag doesn't come along
        (self.mods / 'chain/text/en.json').write_text('damaged')
        os.chmod(self.mods / 'chain/text/en.json', stat.S_IREAD)
        os.chmod(self.mods / 'chain/text', stat.S_IREAD | stat.S_IEXEC)
        self.assertEqual(self.install(), ['chain'])
        self.assertEqual(read(self.mods / 'chain'), self.CHAIN)
        self.clean()

    def test_a_stop_at_any_point(self):
        """A process that ends before each rename and each written file: the old or the new folder is what the next run
        finds, whole, and that run finishes the job."""
        class Dead(BaseException):
            pass
        old = dict(self.CHAIN)
        new = {**old, 'README.md': 'two', 'text/fr.json': 'fr'}
        stops = 0
        while True:
            mod_folders.remove(self.mods)
            write(self.source / 'chain', {'README.md': 'one'})
            (self.source / 'chain/text/fr.json').unlink(missing_ok=True)
            self.install()
            write(self.source / 'chain', new)
            left, real_rename, real_fsync = [stops], os.rename, os.fsync

            def step(real):
                def call(*a):
                    if left[0] <= 0:   # dead from here on: nothing else reaches the disk either
                        raise Dead
                    left[0] -= 1
                    return real(*a)
                return call
            with mock.patch.object(os, 'rename', step(real_rename)), mock.patch.object(os, 'fsync', step(real_fsync)), \
                    mock.patch.object(os, 'rmdir', side_effect=Dead):
                try:
                    self.install()
                except Dead:
                    pass
            finished = left[0] > 0
            at = self.mods / 'chain'
            if not at.exists():   # between the two renames
                at = self.mods / (mod_folders.OLD + 'chain')
            self.assertIn(read(at), (old, new), f'after {stops} calls')
            self.install()
            self.assertEqual(read(self.mods / 'chain'), new, f'after {stops} calls')
            self.clean()
            if finished:
                break
            stops += 1
        self.assertGreater(stops, len(new) + 1)

    def test_a_folder_that_cannot_be_written(self):
        self.install()
        write(self.source / 'chain', {'README.md': 'two'})
        write(self.source / 'ending', {'README.md': 'two'})
        real = os.rename

        def refuse(src, dst):
            if Path(src) == self.mods / 'chain':
                raise PermissionError(13, 'in use')
            return real(src, dst)
        with mock.patch.object(os, 'rename', refuse), mock.patch.object(mod_folders, 'RENAME_SECONDS', 0):
            with self.assertRaises(mod_folders.FolderError) as e:
                self.install()
        self.assertEqual((list(e.exception.failed), e.exception.changed), (['chain'], ['ending']))
        self.assertEqual(read(self.mods / 'chain'), self.CHAIN)   # the old one, whole
        self.clean()

    def test_system_files_are_no_difference(self):
        self.install()
        write(self.mods / 'chain', {'.DS_Store': 'x', 'pictures/Thumbs.db': 'x'})
        self.assertEqual(self.install(), [])
        write(self.source / 'chain', {'.DS_Store': 'x'})
        self.assertEqual(self.install(), [])

    def test_place_and_remove(self):
        self.install()
        mod_folders.place(None, self.mods, 'chain')
        self.assertFalse((self.mods / 'chain').exists())
        self.clean()

    def test_the_repositorys_folders(self):
        have = mod_folders.sources(ROOT / 'tools' / 'data' / 'builtin-mods')
        self.assertIn('target-lines', have)
        self.assertEqual(mod_folders.install(ROOT / 'tools' / 'data' / 'builtin-mods', self.mods, self.said.append), sorted(have))
        sys.path.insert(0, str(ROOT / 'tools'))
        import check_mod_folders
        for mid in have:
            self.assertEqual(check_mod_folders.Folder(self.mods / mid, installed=True).wrong, [])
            self.assertTrue(mod_folders.says_builtin(self.mods / mid))


if __name__ == '__main__':
    unittest.main()
