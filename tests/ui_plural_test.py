"""Plural forms of the counted menu texts (runtime/ui_plural.h) and the texts that carry them (runtime/ui_text.c).

    python tests/ui_plural_test.py -v      (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>)
"""
import re
import subprocess
import tempfile
import unittest
from pathlib import Path

from menu_text_test import tables
from mod_catalog_test import ROOT, clang

ONE_OF = {   # the one-form id and the plain "many" id it stands for
    'UI_CAT_LIBRARY_GROUP_TAG_ONE': 'UI_CAT_LIBRARY_GROUP_TAG',
}


def specs(b):
    return re.findall(rb'%[-+ #0-9.]*[a-z]', b)


@unittest.skipUnless(clang(), 'needs clang (MSYS2 UCRT64, or XCX_CLANG)')
class PluralTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.exe = Path(cls.tmp.name) / 'ui_plural_check.exe'
        subprocess.run([clang(), '-std=gnu17', '-Wall', '-Wextra', f'-I{ROOT / "runtime"}',
                        str(ROOT / 'tests/ui_plural_check.c'), '-o', str(cls.exe)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def forms(self, lang, *ns):
        out = subprocess.run([str(self.exe), lang, *map(str, ns)], capture_output=True, text=True, check=True).stdout
        return out.splitlines()[0].split()

    def test_english(self):
        self.assertEqual(self.forms('en', 0, 1, 2, 11, 21), ['1', '0', '1', '1', '1'])

    def test_chinese_has_one_form(self):
        self.assertEqual(self.forms('zh-Hans', 0, 1, 2, 21), ['1'] * 4)

    def test_id_choice(self):
        self.assertEqual(subprocess.run([str(self.exe), 'en'], capture_output=True, text=True).stdout.splitlines()[0], '1 1 1')


class TextsTest(unittest.TestCase):
    def test_every_language_has_the_forms_with_the_same_arguments(self):
        tabs = tables()
        for name in ('text_en', 'text_zh_hans'):
            t = tabs[name]
            for one, many in ONE_OF.items():
                self.assertIn(one, t, f'{name} lacks {one}')
                self.assertEqual(specs(t[one]), specs(t[many]), f'{name}: {one} against {many}')
        t = tabs['text_en']   # the English one-forms read as one
        for one in ONE_OF:
            if one in t:
                self.assertNotRegex(t[one].decode(), r'%d (mods|settings|parts|entries|changes|need)\b', one)


if __name__ == '__main__':
    unittest.main()
