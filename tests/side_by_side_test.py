"""tests/side_by_side.py: a file whose tests run several at a time says the same as one after the other.

    python tests/side_by_side_test.py -v
"""
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

TESTS = Path(__file__).resolve().parent
HEAD = 'import sys, threading, time, unittest\nfrom side_by_side import load_tests\n'
TAIL = "\nif __name__ == '__main__':\n    unittest.main()\n"

EVERY_KIND = '''
made = []
class Kinds(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        made.append(1)
        print('made', len(made), file=sys.stderr)
    @classmethod
    def tearDownClass(cls):
        print('gone', file=sys.stderr)
    def setUp(self): self.addCleanup(lambda: None)
    def test_a_pass(self): time.sleep(0.2)
    def test_b_fail(self): self.assertEqual(1, 2, 'not the same')
    def test_c_error(self): raise OSError('broke')
    def test_d_skip(self): self.skipTest('no reason')
    def test_e_parts(self):
        for i in range(4):
            with self.subTest(i=i):
                if i == 3: self.skipTest('part')
                self.assertNotIn(i, (1, 2))
    @unittest.expectedFailure
    def test_f_known(self): self.fail()
    @unittest.expectedFailure
    def test_g_mended(self): pass
    def test_h_cleanup(self): self.addCleanup(self.fail, 'late')
class Off(unittest.TestCase):
    test_none = None
    @unittest.skip('off')
    def test_x(self): pass
    @unittest.skip('off')
    def test_y(self): pass
'''


class SideBySideTest(unittest.TestCase):
    def run_file(self, body, at_a_time, *args):
        with tempfile.TemporaryDirectory() as tmp:
            file = Path(tmp) / 'some_test.py'
            file.write_text(HEAD + body + TAIL, encoding='utf-8')
            r = subprocess.run([sys.executable, str(file), '-v', *args], capture_output=True, text=True, encoding='utf-8', timeout=60,
                               env=dict(os.environ, PYTHONPATH=str(TESTS), XCX_TEST_SIDE_BY_SIDE=str(at_a_time)))
        said = re.sub(r'( in )[\d.]+s', r'\1', r.stderr.replace(tmp, ''))
        # one after the other, a traceback has the same lines of the test and none of the helper
        self.assertNotIn('side_by_side.py', said)
        return r.returncode, said

    def test_the_output_is_the_same(self):
        one, four = self.run_file(EVERY_KIND, 1), self.run_file(EVERY_KIND, 4)
        self.assertEqual(one, four)
        self.assertEqual(four[0], 1)
        self.assertIn("test_d_skip", four[1])
        self.assertIn("skipped 'no reason'", four[1])
        self.assertIn('Ran 10 tests', four[1])
        self.assertEqual((four[1].count('made 1'), four[1].count('made 2'), four[1].count('gone')), (1, 0, 1))

    def test_they_run_at_the_same_time(self):
        body = ('meet = threading.Barrier(3, timeout=20)\nclass Meet(unittest.TestCase):\n'
                + ''.join(f'    def test_{i}(self): meet.wait()\n' for i in range(3)))
        code, said = self.run_file(body, 3)
        self.assertEqual(code, 0, said)

    def test_a_class_that_cannot_be_set_up_fails(self):
        body = ('class Bad(unittest.TestCase):\n    @classmethod\n    def setUpClass(cls): raise OSError("no compiler")\n'
                '    def test_a(self): pass\n    def test_b(self): pass\n')
        self.assertEqual(self.run_file(body, 4), self.run_file(body, 1))
        self.assertEqual(self.run_file(body, 4)[0], 1)

    def test_failfast_ends_it(self):
        body = 'class Fast(unittest.TestCase):\n    def test_a(self): self.fail()\n    def test_b(self): pass\n'
        self.assertEqual(self.run_file(body, 4, '--failfast'), self.run_file(body, 1, '--failfast'))


if __name__ == '__main__':
    unittest.main()
