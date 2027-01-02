"""The ultrawide fit's on-screen tests (recomp/patches-upd.txt, set uifit). No game files required.

The interface engine leaves out what lies wholly beside the 16:9 canvas, and each copy of that test has two sites: max x
against the canvas's left end, min x against its right end. Both take the frame's ends from the patch page instead. A copy
with only one of them, or none, loses pieces at a side of a wide frame.
"""
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'recomp'))

import patches  # noqa: E402

BASE = 0x7000000000
ENGINE = range(0xa20000, 0xa48000)   # the interface engine
LEFT, RIGHT = 0x70, 0x74             # patch page: the canvas range the frame shows (runtime/resolution.c ui_fit_init)
# The max x site of each copy of the test. 0xa24454 is the one before an element is drawn, on its mask (#526).
COPIES = [0xa24454, 0xa256a4, 0xa2f5c8, 0xa32280, 0xa3479c, 0xa35900,
          0xa3608c, 0xa361e4, 0xa3cbd0, 0xa3ccd8, 0xa3ce30]


def compare(w):
    """(kind, register, compared register or None for 0.0, condition and flags) of an fcmp or fccmp of singles."""
    if w & 0xffe0fc1f in (0x1e202000, 0x1e202008):
        return 'fcmp', w >> 5 & 31, None if w & 8 else w >> 16 & 31, None
    if w & 0xffe00c10 == 0x1e200400:
        return 'fccmp', w >> 5 & 31, w >> 16 & 31, (w >> 12 & 15, w & 15)
    return None


def load_slot(w):
    """(target s register, base register, offset) of ldr s<t>, [x<n>, #offset], or None."""
    return (w & 31, w >> 5 & 31, (w >> 10 & 0xfff) * 4) if w & 0xffc00000 == 0xbd400000 else None


class UiFitSites(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        table = patches.load(ROOT / 'recomp' / 'patches-upd.txt', [('main', BASE, 0x2000000)])
        fit = [s[0] for s in table.sets].index('uifit')
        words = table.for_module('main', BASE)
        cls.sites = {}   # offset: (original word, replacement words, patch page slot)
        for off, alts in table.sites['main'].items():
            for i, (k, _, orig) in enumerate(alts):
                if k != fit or off not in ENGINE:
                    continue
                repl = words[BASE + off][i][1]
                slots = [s[2] for s in map(load_slot, repl) if s]
                if slots and slots[0] in (LEFT, RIGHT):
                    cls.sites[off] = orig, repl, slots[0]
        cls.page = table.page

    def test_every_copy_is_there(self):
        self.assertEqual([o for o in sorted(self.sites) if self.sites[o][2] == LEFT], COPIES)

    def test_each_copy_has_both_ends(self):
        order = [self.sites[o][2] for o in sorted(self.sites)]
        self.assertTrue(order)
        self.assertEqual(order, [LEFT, RIGHT] * (len(order) // 2))
        offs = sorted(self.sites)
        for lo, hi in zip(offs[::2], offs[1::2]):
            self.assertLess(hi - lo, 0x40, f'main+{lo:#x} and main+{hi:#x} are not one test')

    def test_only_the_limit_changes(self):
        for off, (orig, repl, slot) in self.sites.items():
            with self.subTest(site=f'main+{off:#x}'):
                self.assertEqual(len(repl), 3)
                target, base, _ = load_slot(repl[1])
                self.assertEqual(repl[0], patches.adrp(BASE + off, self.page, base))
                was, now = compare(orig), compare(repl[2])
                self.assertIsNotNone(was)
                self.assertEqual((now[0], now[1], now[3]), (was[0], was[1], was[3]))
                self.assertEqual(now[2], target)
                self.assertNotEqual(target, now[1])
                self.assertEqual(was[2] is None, slot == LEFT)   # the canvas's left end is the literal 0.0


if __name__ == '__main__':
    unittest.main()
