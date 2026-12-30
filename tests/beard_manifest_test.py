"""tools/beard_manifest.py: the text of facial-hair-styles.txt, how it is read back and how it is put in place.

Run: python tests/beard_manifest_test.py -v
"""
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import beard_manifest as bman  # noqa: E402

UPPER = ('fc121003', 'fc131001', 'fc131002', 'fc131003')   # donor names as the tool lists them; the manifest module does not look at them
LOWER = ('fc121001', 'fc121002', 'fc121003', 'fc131001', 'fc131002', 'fc131003', 'fc181010', 'fc181030')
HEADER = 'xcx-facial-hair-styles 1\n'


def mesh_line(head='fc121001', tag='U2', offset=4096, stride=16, first=3, last=40, runs='3-17,20,22-40'):
    return 'mesh %s %s %d %d %d %d %s %s %s' % (head, tag, offset, stride, first, last, '11' * stride, '22' * stride, runs)


def fit_line(head='fc121001', tag='U2', numbers='69 35 53 0 1610 -80'):
    return 'fit %s %s %s' % (head, tag, numbers)


class Limits(unittest.TestCase):
    def test_the_limits_are_the_runtimes(self):
        self.assertEqual((bman.MAX_UPPER, bman.MAX_LOWER), (4, 8))   # AVATAR_BEARD_MAX_MUSTACHES and AVATAR_BEARD_MAX_BEARDS in runtime/avatar_beard.h
        self.assertGreaterEqual(min(bman.MAX_UPPER, bman.MAX_LOWER), 3)

    def test_the_head_that_locates_the_manifest_is_one_of_the_heads(self):
        self.assertIn(bman.ANCHOR_HEAD, bman.HEADS)
        self.assertGreaterEqual(len(bman.HEADS), 3)


class Text(unittest.TestCase):
    def test_written_text_reads_back(self):
        last_beard = 'D%d' % bman.MAX_LOWER
        lines = [mesh_line(), mesh_line(head='fc131003', tag=last_beard, first=0, last=0, runs='0')]
        m = bman.parse_manifest(bman.manifest_text(UPPER, LOWER[:3], lines))
        self.assertEqual((m['version'], m['upper'], m['lower']), (bman.MANIFEST_VERSION, len(UPPER), 3))
        self.assertEqual([(x['head'], x['upper'], x['n']) for x in m['meshes']], [('fc121001', True, 2), ('fc131003', False, bman.MAX_LOWER)])
        self.assertEqual(m['meshes'][0]['vertices'], [(3, 17), (20, 20), (22, 40)])
        self.assertEqual((m['meshes'][0]['offset'], m['meshes'][0]['stride']), (4096, 16))

    def test_the_version_line_comes_first_then_the_counts_and_the_mesh_lines(self):
        text = bman.manifest_text(UPPER[:1], LOWER[:2], [mesh_line()])
        lines = text.splitlines()
        self.assertEqual(lines[0], 'xcx-facial-hair-styles 1')
        self.assertEqual(lines[1:3], ['upper 1', 'lower 2'])
        self.assertEqual(lines[3], 'styles ' + bman.styles_hash(UPPER[:1], LOWER[:2]))
        self.assertTrue(lines[4].startswith('mesh fc121001 U2 4096 16 3 40 '))
        self.assertEqual(lines[5:], ['# upper 1: fc121003', '# lower 1: fc121001', '# lower 2: fc121002'])
        self.assertTrue(text.endswith('\n'))

    def test_a_manifest_without_styles_is_four_lines(self):
        self.assertEqual(bman.manifest_text((), (), []), 'xcx-facial-hair-styles 1\nupper 0\nlower 0\nstyles e3b0c44298fc1c14\n')

    def test_the_hash_line_is_for_the_styles_that_are_written(self):
        m = bman.parse_manifest(bman.manifest_text(['a'] * (bman.MAX_UPPER + 5), ['b'] * (bman.MAX_LOWER + 12), []))
        self.assertEqual(m['styles'], bman.styles_hash(['a'] * bman.MAX_UPPER, ['b'] * bman.MAX_LOWER))

    def test_a_longer_list_is_cut_to_the_limits(self):
        m = bman.parse_manifest(bman.manifest_text(['a'] * (bman.MAX_UPPER + 5), ['b'] * (bman.MAX_LOWER + 12), []))
        self.assertEqual((m['upper'], m['lower']), (bman.MAX_UPPER, bman.MAX_LOWER))


class StylesHash(unittest.TestCase):
    """The definition in docs/facial-hair-mod.md, "The manifest": the first 8 bytes of the SHA-256 of the donor names joined with newlines."""

    def test_test_vectors(self):
        self.assertEqual(bman.styles_hash((), ()), 'e3b0c44298fc1c14')   # the SHA-256 of the empty text starts e3b0c44298fc1c149afbf4c8996fb924
        self.assertEqual(bman.styles_hash(('fc121003', 'fc131001'), ('fc121001',)), 'cdf26da00f3223d9')
        self.assertEqual(bman.styles_hash(['fc121003', 'fc131001', 'fc121001'], []), 'cdf26da00f3223d9')   # lists or tuples; the counts are the manifest's own lines

    def test_it_is_16_lowercase_hex_digits(self):
        self.assertRegex(bman.styles_hash(UPPER, LOWER), '^[0-9a-f]{16}$')

    def test_the_order_and_the_names_change_it(self):
        base = bman.styles_hash(UPPER[:2], LOWER[:2])
        self.assertNotEqual(base, bman.styles_hash(UPPER[1::-1], LOWER[:2]))
        self.assertNotEqual(base, bman.styles_hash(UPPER[:2], LOWER[1::-1]))
        self.assertNotEqual(base, bman.styles_hash(UPPER[:2], LOWER[:1]))
        self.assertNotEqual(bman.styles_hash(('ab', 'c'), ()), bman.styles_hash(('a', 'bc'), ()))


class Reading(unittest.TestCase):
    def test_the_styles_line_is_read_and_may_be_missing(self):
        self.assertEqual(bman.parse_manifest(HEADER + 'styles 0123456789abcdef\n')['styles'], '0123456789abcdef')
        self.assertIsNone(bman.parse_manifest(HEADER + 'upper 1\n')['styles'])   # a manifest of an earlier tool

    def test_a_malformed_styles_line_is_refused(self):
        for line in ('styles', 'styles 0123456789abcde', 'styles 0123456789abcdef0', 'styles 0123456789ABCDEF', 'styles 0123456789abcdeg', 'styles \u0661123456789abcdef',
                     'styles 0123456789abcdef x'):
            with self.subTest(line=line), self.assertRaisesRegex(bman.ManifestError, 'line 2: "styles" takes 16 lowercase hex digits'):
                bman.parse_manifest(HEADER + line + '\n')

    def test_counts_are_limited_when_read(self):
        for body, want in (('upper -3\nlower 99\n', (0, bman.MAX_LOWER)), ('upper 99\nlower -1\n', (bman.MAX_UPPER, 0)), ('upper 0\nlower 0\n', (0, 0))):
            m = bman.parse_manifest(HEADER + body)
            self.assertEqual((m['upper'], m['lower']), want, body)

    def test_blank_comment_and_unknown_lines_are_skipped(self):
        m = bman.parse_manifest('\n# a note\n' + HEADER + '\n# another\nupper 2\nsomething else 5\n\nlower 3\n')
        self.assertEqual((m['upper'], m['lower'], m['meshes']), (2, 3, []))

    def test_a_file_without_a_version_line_first_is_refused(self):
        for text in ('', '\n# only a comment\n', 'upper 1\nlower 1\n', 'upper 1\n' + HEADER, 'xcx-facial-hair-styles\n', 'xcx-facial-hair-styles 1 extra\n', 'mesh x\n' + HEADER):
            with self.subTest(text=text), self.assertRaisesRegex(bman.ManifestError, 'version line'):
                bman.parse_manifest(text)

    def test_only_version_1_is_read(self):
        for version in ('0', '2', '10', '01x', '-1', '', '²', '١', '1_0', '9' * 5000):
            with self.subTest(version=version[:12]), self.assertRaises(bman.ManifestError):
                bman.parse_manifest('xcx-facial-hair-styles %s\nupper 1\n' % version)
        with self.assertRaisesRegex(bman.ManifestError, 'line 1: format version 2 is not the one this tool knows'):
            bman.parse_manifest('xcx-facial-hair-styles 2\nupper 1\n')
        self.assertEqual(bman.parse_manifest('xcx-facial-hair-styles 1\n')['version'], 1)

    def test_a_second_version_line_is_refused(self):
        with self.assertRaisesRegex(bman.ManifestError, 'line 3: a second version line'):
            bman.parse_manifest(HEADER + 'upper 1\n' + HEADER)

    def test_a_fit_line_names_the_bones_and_the_point_of_a_style(self):
        m = bman.parse_manifest(bman.manifest_text(UPPER[:2], LOWER[:1], [mesh_line(), fit_line()]))
        self.assertEqual(m['fits'], [dict(head='fc121001', upper=True, n=2, bones=69, first=35, last=53, pivot=(0, 1610, -80))])
        self.assertEqual(len(m['meshes']), 1)

    def test_malformed_lines_are_refused_with_their_line_number(self):
        bad = {
            'upper many': 'line 3',
            'upper': 'one whole number',
            'upper 1 2': 'one whole number',
            'mesh fc121001 U2 4096 16': 'mesh line has 9 fields',
            mesh_line(head='fc999999'): 'not one of the heads',
            mesh_line(tag='U%d' % (bman.MAX_UPPER + 1)): 'not a style',
            mesh_line(tag='D%d' % (bman.MAX_LOWER + 1)): 'not a style',
            mesh_line(tag='U0'): 'not a style',
            mesh_line(tag='X1'): 'not a style',
            mesh_line(tag='U'): 'not a style',
            mesh_line().replace(' 16 ', ' 0 ', 1): 'not a vertex range',
            mesh_line(stride=bman.MAX_STRIDE + 1): 'not a vertex range',
            mesh_line(first=40, last=3, runs='3-40'): 'not a vertex range',
            mesh_line().replace(' 11', ' zz', 1): 'does not parse',
            mesh_line().replace('1111 ', '11 ', 1): 'must be 16 bytes',
            mesh_line(runs='3-17,20,22-39'): 'ascending runs',
            mesh_line(runs='4-40'): 'ascending runs',
            mesh_line(runs='3-17,10-40'): 'ascending runs',
            mesh_line(runs='3-1-40'): 'does not parse',
            mesh_line(runs='3-'): 'does not parse',
            fit_line(numbers='69 35 53'): 'fit line has 8 fields',
            fit_line(head='fc999999'): 'not one of the heads',
            fit_line(tag='D%d' % (bman.MAX_LOWER + 1)): 'not a style',
            fit_line(numbers='69 53 35 0 0 0'): 'not a bone range',
            fit_line(numbers='69 35 69 0 0 0'): 'not a bone range',
            fit_line(numbers='257 35 69 0 0 0'): 'not a bone range',
            fit_line(numbers='69 -35 53 0 0 0'): 'does not parse',
            fit_line(numbers='69 35 53 0 0 1.5'): 'does not parse',
        }
        for text, why in bad.items():
            with self.subTest(text=text), self.assertRaisesRegex(bman.ManifestError, why):
                bman.parse_manifest(HEADER + 'upper 1\n' + text + '\n')

    def test_numbers_that_int_would_take_but_are_not_plain_digits_are_refused(self):
        for number in ('²', '٣', '1_0', '+5', '5.0', '9' * 5000, '0x10'):
            for text in ('upper %s' % number, mesh_line().replace(' 4096 ', ' %s ' % number, 1), mesh_line(tag='U' + number), mesh_line(runs='3-%s' % number)):
                with self.subTest(text=text[:60]), self.assertRaises(bman.ManifestError):   # never a bare ValueError
                    bman.parse_manifest(HEADER + text + '\n')

    def test_refusals_hold_without_assert_statements(self):
        code = ('import beard_manifest as m\n'
                'for t in ("upper 1\\n", "xcx-facial-hair-styles 2\\n", "xcx-facial-hair-styles 1\\nupper \\u00b2\\n"):\n'
                '    try:\n        m.parse_manifest(t)\n    except m.ManifestError:\n        continue\n    raise SystemExit("accepted " + repr(t))\n')
        result = subprocess.run([sys.executable, '-O', '-c', code], cwd=ROOT / 'tools', capture_output=True, text=True)
        self.assertEqual((result.returncode, result.stderr), (0, ''))


class Writing(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.folder = Path(self.tmp.name)
        self.addCleanup(self.tmp.cleanup)
        self.path = self.folder / bman.MANIFEST_NAME

    def names(self):
        return sorted(p.name for p in self.folder.iterdir())

    def test_a_manifest_is_created_and_then_replaced(self):
        bman.write_manifest(str(self.folder), 'first\n')
        self.assertEqual(self.path.read_text(), 'first\n')
        bman.write_manifest(str(self.folder), 'second\n')
        self.assertEqual((self.path.read_text(), self.names()), ('second\n', [bman.MANIFEST_NAME]))

    def test_the_text_is_written_with_unix_line_ends(self):
        bman.write_manifest(str(self.folder), bman.manifest_text(UPPER[:1], (), []))
        self.assertNotIn(b'\r', self.path.read_bytes())

    def test_a_failed_replace_keeps_the_old_manifest_and_leaves_no_temporary_file(self):
        bman.write_manifest(str(self.folder), 'old\n')
        with mock.patch.object(bman.os, 'replace', side_effect=OSError('locked')):
            with self.assertRaisesRegex(OSError, 'locked'):
                bman.write_manifest(str(self.folder), 'new\n')
        self.assertEqual((self.path.read_text(), self.names()), ('old\n', [bman.MANIFEST_NAME]))

    def test_a_failed_write_keeps_the_old_manifest_and_leaves_no_temporary_file(self):
        bman.write_manifest(str(self.folder), 'old\n')
        with self.assertRaises(UnicodeEncodeError):
            bman.write_manifest(str(self.folder), 'half\n\ud800')
        self.assertEqual((self.path.read_text(), self.names()), ('old\n', [bman.MANIFEST_NAME]))


if __name__ == '__main__':
    unittest.main()
