"""The C that recomp/save_pages.py emits at the Save/Load screen's pad site (main+0x6661c0). No game files.

The game moves the cursor from W8 but tests confirm, cancel and Minus on W20, so the hook must hand both the same mask.
"""
import sys
import unittest
from pathlib import Path
from types import SimpleNamespace

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'recomp'))

import save_pages  # noqa: E402

BASE = 0x7000000000


class PadSite(unittest.TestCase):
    def setUp(self):
        self.mod = SimpleNamespace(base=BASE)

    def test_the_mask_goes_to_w8_and_w20(self):
        code = save_pages.site(self.mod, BASE + save_pages.PAD_SITE)
        self.assertIn('c->x[8] = rt_save_pages_pad(c->x[19], (uint32_t)c->x[8]);', code)
        self.assertIn('c->x[20] = (uint32_t)c->x[20] & (uint32_t)c->x[8];', code)
        self.assertLess(code.index('c->x[8] ='), code.index('c->x[20] ='), 'W20 is cut after the hook set W8')

    def test_registers_are_plain_assignments(self):
        # recomp/regs.py only recognizes `c->x[N] = ...`, not a compound assignment
        code = save_pages.site(self.mod, BASE + save_pages.PAD_SITE)
        self.assertNotIn('&=', code)

    def test_other_addresses_get_no_pad_code(self):
        self.assertNotIn('rt_save_pages_pad', save_pages.site(self.mod, BASE + 0x6661c4))


if __name__ == '__main__':
    unittest.main()
