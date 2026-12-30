"""Runs the tests of a file several at a time, for files whose tests mostly wait for the program they start.

    from side_by_side import load_tests  # noqa: F401      (in the test file; unittest calls it)

Only for a file whose tests share nothing but what setUpClass made: each has folders and processes of its own, and none
changes os.environ, the current folder or a module (mock.patch). The tests run on threads of this one process.

unittest still loads the tests, runs setUpClass and tearDownClass once and prints each result in the usual order, so
the output and the exit code are the same as without this. XCX_TEST_SIDE_BY_SIDE is how many run at a time (default 4);
1 is one after the other, and so is naming a test on the command line.
"""
import os
import unittest
from concurrent.futures import ThreadPoolExecutor

AT_A_TIME = 4


class Record(unittest.TestResult):
    """What one test told its result, to be told again to the real one."""

    def __init__(self):
        super().__init__()
        self.told = []

    def replay(self, result):
        for name, args in self.told:
            tell = getattr(result, name, None)
            if tell or name != 'addDuration':   # which came with Python 3.12
                tell(*args)


def _recorded(name):
    def tell(self, *args):
        self.told.append((name, args))
    return tell


for _name in ('startTest', 'stopTest', 'addSuccess', 'addError', 'addFailure', 'addSkip', 'addExpectedFailure',
              'addUnexpectedSuccess', 'addSubTest', 'addDuration'):
    setattr(Record, _name, _recorded(_name))


class Group:
    """The tests of one class. They all start when unittest comes to the first, which is after setUpClass."""

    def __init__(self, tests, at_a_time):
        self.tests, self.at_a_time, self.pool, self.left = tests, at_a_time, None, len(tests)
        self.runs = {}
        for test in tests:
            self.runs[test] = test.run
            test.run = lambda result=None, test=test: self.turn(test, result)

    @staticmethod
    def record(run):
        record = Record()
        run(record)
        return record

    def turn(self, test, result):
        """In the place of test.run(result): waits for the test's own run and tells its result."""
        if result is None:   # not from a suite
            return self.runs[test]()
        if self.pool is None:
            self.pool = ThreadPoolExecutor(self.at_a_time)
            self.ended = {t: self.pool.submit(self.record, run) for t, run in self.runs.items()}
        try:
            self.ended.pop(test).result().replay(result)
        except BaseException:   # Ctrl+C
            self.pool.shutdown(wait=False, cancel_futures=True)
            raise
        self.left -= 1
        if result.shouldStop or not self.left:   # --failfast: unittest asks for no more, and tearDownClass comes next
            self.pool.shutdown(cancel_futures=True)
        return result


def _classes(suite, found):
    for test in suite:
        if isinstance(test, unittest.TestSuite):
            _classes(test, found)
        elif isinstance(test, unittest.TestCase):
            found.setdefault(type(test), []).append(test)
    return found


def load_tests(loader, tests, pattern):
    at_a_time = int(os.environ.get('XCX_TEST_SIDE_BY_SIDE') or AT_A_TIME)
    if at_a_time > 1:
        for group in _classes(tests, {}).values():
            if len(group) > 1:
                Group(group, at_a_time)
    return tests
