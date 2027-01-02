"""The F1 menu's Credits tab (runtime/ui/credits_page.cpp), through tests/credits_page_check.cpp with Dear ImGui and no window, in
both Menu styles: the list shows everyone once, the cursor goes from the first row to the last and out at both ends, the
text beside it follows and scrolls. No game files.

    python tests/credits_page_test.py    (needs clang++: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without one,
    and fails with XCX_REQUIRE_CLANG set)
"""
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tests'))
from mods_priority_test import clangxx  # noqa: E402


class CreditsPage(unittest.TestCase):
    def test_check(self):
        if not clangxx():
            if os.environ.get('XCX_REQUIRE_CLANG'):
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('needs clang (MSYS2 UCRT64, or XCX_CLANG)')
        im, ui = ROOT / 'runtime' / 'third_party' / 'imgui', ROOT / 'runtime' / 'ui'
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
            (Path(tmp) / 'cfg_rows_list.h').write_text('CFG_CREDIT("A", NULL, "jmars125", NULL)\n', encoding='utf-8')
            exe = Path(tmp) / 'credits_page_check.exe'
            c = subprocess.run([clangxx(), '-x', 'c', '-std=gnu11', '-O0', '-w', f'-I{tmp}', f'-I{ROOT / "runtime"}', '-c', ROOT / 'runtime' / 'credits.c',
                                '-o', Path(tmp) / 'credits.o'], capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            c = subprocess.run([clangxx(), '-std=gnu++20', '-O0', '-w', f'-I{im}', f'-I{ROOT / "runtime"}', ROOT / 'tests' / 'credits_page_check.cpp',
                                ui / 'credits_page.cpp', *[im / f'{n}.cpp' for n in ('imgui', 'imgui_draw', 'imgui_tables', 'imgui_widgets')],
                                Path(tmp) / 'credits.o', '-o', exe] + (['-static'] if os.name == 'nt' else []), capture_output=True, text=True)
            self.assertEqual(c.returncode, 0, c.stderr)
            r = subprocess.run([exe], capture_output=True, text=True, timeout=60)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr)


if __name__ == '__main__':
    unittest.main()
