"""tools/import_game.py on made-up game folders. No game data here.

Run: python tests/import_game_test.py -v
"""
import contextlib
import io
import sys
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / 'tools'), str(ROOT / 'tests')]
import import_game  # noqa: E402
from installer.runner import InstallError  # noqa: E402
from installer_game_test import CODE, IMAGE, Folders  # noqa: E402


class ImportGameTest(Folders):
    def run_import(self, source):
        with contextlib.redirect_stdout(io.StringIO()):
            import_game.import_game(source, self.dir / 'out', self.dir / 'temp', found=mock.Mock())

    def image(self):
        return self.dir / 'out' / 'romfs' / 'romfs.bin'

    def test_a_folder_is_imported_with_its_add_on_content(self):
        source = self.game('game')
        (source / 'aoc' / '1').mkdir(parents=True)
        (source / 'aoc' / '1' / 'one.bin').write_bytes(b'add-on')
        self.run_import(source)
        out = self.dir / 'out'
        self.assertEqual({f.name: f.read_bytes() for f in (out / 'exefs').iterdir()}, CODE)
        self.assertEqual(self.image().read_bytes(), IMAGE)
        self.assertTrue((out / 'romfs' / 'index.json').is_file())
        self.assertEqual((out / 'aoc' / '1' / 'one.bin').read_bytes(), b'add-on')

    def test_a_second_import_replaces_a_damaged_image_and_keeps_a_good_one(self):
        source = self.game('game')
        self.run_import(source)
        with mock.patch.object(import_game.steps.extracted, 'take_image', side_effect=AssertionError('taken again')):
            self.run_import(source)
        self.image().unlink()   # a hard link to the source: not written through
        self.image().write_bytes(b'short')
        self.run_import(source)
        self.assertEqual(self.image().read_bytes(), IMAGE)

    def test_a_damaged_game_is_refused(self):
        with self.assertRaises(InstallError) as caught:
            self.run_import(self.game('game', b'another image'))
        self.assertEqual(caught.exception.id, 'extract.romfs_mismatch')
        self.assertFalse(self.image().exists())


if __name__ == '__main__':
    unittest.main()
