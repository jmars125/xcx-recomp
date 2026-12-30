"""Bigger Item Stacks (runtime/stack_size.c): the game's two 99 checks and its quantity box with the hooks' answers, for every
item type and count, on and off; the mod's switch; and that the mod has no settings.

    python tests/stack_size_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from mod_catalog_card_test import ROOT, clang   # noqa: E402


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class StackSizeTest(unittest.TestCase):
    def run_check(self, game):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('check' + ('.exe' if os.name == 'nt' else ''))
            rt = ROOT / 'runtime'
            subprocess.run([clang(), '-O1', f'-I{rt}', f'-I{rt / "platform"}', f'-DGAME="{game}"', '-Wall', '-Wextra',
                            '-Werror', '-Wno-bitwise-instead-of-logical',
                            *([] if os.name == 'nt' else ['-D__builtin_cpu_supports(feature)=0']),
                            str(ROOT / 'tests/stack_size_check.c'), str(rt / 'stack_size.c'),
                            str(rt / 'catalog_feature_stack_size.c'), '-o', str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=30)
        self.assertEqual(r.returncode, 0, r.stdout)
        return r.stdout

    def test_every_count_and_type(self):
        out = self.run_check('2.0.0')
        for line in ('off most 99', 'on most 255', 'env 255 most 255', 'env original most 99'):
            self.assertIn(line, out)

    def test_another_game_build_keeps_99(self):
        out = self.run_check('1.0.1')
        self.assertIn('on most 99', out)
        self.assertIn('health=2', out)

    def test_a_folder_mod_declares_only_its_health(self):
        self.assertIn('feature health=0', self.run_check('2.0.0'))

    def test_the_mod_has_no_settings(self):
        """On is 255."""
        mod = json.loads((ROOT / 'tools/data/builtin-mods/stack-size/mod.json').read_text(encoding='utf-8'))
        self.assertNotIn('settings', mod)


if __name__ == '__main__':
    unittest.main()
