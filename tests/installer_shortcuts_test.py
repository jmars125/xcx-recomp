"""Linux game shortcuts in temporary user directories. No real desktop or game required."""
import os
import shutil
import subprocess
import sys
import tempfile
import time
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from installer import shortcuts  # noqa: E402


@unittest.skipUnless(sys.platform == 'linux', 'Linux desktop entries')
class ShortcutsTest(unittest.TestCase):
    def setUp(self):
        self.home = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.enterContext(mock.patch.dict(os.environ, HOME=str(self.home), XDG_DATA_HOME=str(self.home / 'data')))
        self.game = self.home / '遊び = 50% "$HOME" `dir` \\\\ %f'
        self.game.mkdir()
        exe = self.game / 'xcx'
        exe.write_text('#!/bin/sh\nprintf "%s\\\\n" "$PWD" "$#" > launched\n')
        exe.chmod(0o755)
        self.desktop = self.home / 'Bureau'
        self.desktop.mkdir()
        self.xdg = self.enterContext(mock.patch('subprocess.check_output', return_value=str(self.desktop) + '\n'))

    def test_separate_destinations(self):
        menu = shortcuts.create(self.game, False)
        self.xdg.assert_not_called()
        self.assertEqual(menu.parent, self.home / 'data/applications')
        desktop = shortcuts.create(self.game, True)
        self.assertEqual(desktop.parent, self.desktop)
        self.assertTrue(os.access(desktop, os.X_OK))
        self.assertEqual(menu.read_bytes(), desktop.read_bytes())
        self.assertIn('%%f', menu.read_text())

    def test_disabled_desktop_and_relative_data_home(self):
        self.xdg.return_value = str(self.home)
        with self.assertRaises(OSError):
            shortcuts.create(self.game, True)
        os.environ['XDG_DATA_HOME'] = 'relative'
        self.assertEqual(shortcuts.create(self.game, False).parent, self.home / '.local/share/applications')

    def test_missing_xdg_tool(self):
        self.xdg.side_effect = FileNotFoundError
        with self.assertRaises(OSError):
            shortcuts.create(self.game, True)
        (self.home / 'Desktop').mkdir()
        self.assertEqual(shortcuts.create(self.game, True).parent, self.home / 'Desktop')

    def test_no_overwrite(self):
        path = shortcuts.create(self.game, True)
        path.write_text('custom')
        with self.assertRaises(FileExistsError):
            shortcuts.create(self.game, True)
        self.assertEqual(path.read_text(), 'custom')
        link = self.home / 'data/applications' / path.name
        link.parent.mkdir(parents=True)
        link.symlink_to(path)
        with self.assertRaises(FileExistsError):
            shortcuts.create(self.game, False)
        self.assertEqual(path.read_text(), 'custom')

    def test_missing_game(self):
        with self.assertRaises(FileNotFoundError):
            shortcuts.create(self.home, False)

    @unittest.skipUnless(shutil.which('gio'), 'gio is unavailable')
    def test_launch(self):
        for desktop in (False, True):
            with self.subTest(desktop=desktop):
                path = shortcuts.create(self.game, desktop)
                if shutil.which('desktop-file-validate'):
                    subprocess.run(['desktop-file-validate', path], check=True)
                subprocess.run(['gio', 'launch', path], check=True, timeout=10, stdout=subprocess.DEVNULL)
                marker = self.game / 'launched'
                for _ in range(100):
                    if marker.is_file() and marker.stat().st_size:
                        break
                    time.sleep(0.05)
                self.assertEqual(marker.read_text().splitlines(), [str(self.game), '0'])
                marker.unlink()


if __name__ == '__main__':
    unittest.main()
