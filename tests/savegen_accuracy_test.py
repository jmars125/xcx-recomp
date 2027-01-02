"""The accuracy measurement of the save generator (tools/savegen/accuracy.py) on made-up saves: no game data.

    python tests/savegen_accuracy_test.py -v

The saves are made and changed as in savegen_describe_test.py.
"""
import contextlib
import io
import pickle
import sys
import unittest
from concurrent.futures import ThreadPoolExecutor
from concurrent.futures.process import BrokenProcessPool
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import savegen_describe_test as DT  # noqa: E402  (puts tools/savegen on the path)
import accuracy  # noqa: E402
import held  # noqa: E402

A, B, C, D = (1, 10), (1, 11), (2, 12), (8, 13)


class NumbersTest(unittest.TestCase):
    def test_score(self):
        """Of 4 flags the state makes 3 are right; of 5 the player changed it gives 3."""
        real = {A: 1, B: 1, C: 2, D: 7, (1, 14): 1}
        self.assertEqual(accuracy.score(real, {A: 1, B: 1, C: 2, D: 6}, {}), (75, 60))

    def test_score_base(self):
        """What a new game holds already counts on neither side, unless one of them changes it."""
        base = {A: 1, B: 1, C: 1}
        self.assertEqual(accuracy.score({**base, D: 1}, {**base, D: 1}, base), (100, 100))
        self.assertEqual(accuracy.score({A: 1, C: 1, D: 1}, {**base, D: 1}, base), (100, 50))      # play took B away
        self.assertEqual(accuracy.score({**base, D: 1}, {A: 1, C: 1, D: 1}, base), (50, 100))      # the state did

    def test_score_nothing(self):
        self.assertEqual(accuracy.score({A: 1}, {A: 1}, {A: 1}), (None, None))
        self.assertEqual(accuracy.score({A: 1}, {}, {}), (None, 0))

    def test_table(self):
        """A player with many saves counts as much as one with a single save."""
        def row(player, chapter, n):
            return player, chapter, {'matched': n, 'reproduced': n / 2 if n != 60 else None}
        found = accuracy.table([row(1, 1, 100), row(1, 5, 90), row(1, 3, 80), row(2, 2, 60), row(3, 6, 10),
                                row(1, 11, 30), row(1, 13, 20)])
        self.assertEqual(found, [
            (1, 5, 2, 4, {'matched': [60, 90], 'reproduced': [45]}),
            (6, 9, 1, 1, {'matched': [10], 'reproduced': [5]}), (10, 12, 1, 1, {'matched': [30], 'reproduced': [15]}),
            (13, 14, 1, 1, {'matched': [20], 'reproduced': [10]})])
        self.assertEqual(accuracy.table([]), [])
        self.assertEqual([*map(accuracy.cell, ([60, 90], [60, 70, 95], [50], []))],
                         ['75.0% (60.0 to 90.0)', '75.0% (60.0 to 95.0)', '50.0%', '-'])


class SavesTest(DT.DescribeCase):
    apply = staticmethod(held.apply)

    def run_main(self, *args, pool=None):
        """(exit code or message, what it printed)."""
        out = io.StringIO()
        self.addCleanup(setattr, held, 'apply', self.apply)
        with mock.patch.object(accuracy, 'ProcessPoolExecutor', pool), contextlib.redirect_stdout(out), \
                contextlib.redirect_stderr(io.StringIO()):
            try:
                code = accuracy.main(['--game', str(self.folder), *map(str, args)])
            except SystemExit as e:
                code = e.code
        return code, out.getvalue()

    def save(self, *args):
        """A fake game that has loaded a made state. Party and probes are named: a new game has them, a fake one not."""
        return self.made(*args, '--party', 'solo', '--fn-sites', 'only')[1]

    def player(self, name, *games):
        """A player's folder with these saves, one of them a folder down."""
        folder = self.dir / name
        (folder / 'deeper').mkdir(parents=True)
        for i, g in enumerate(games):
            (folder / ('gamedata-world-%d.bin' % i if i else 'deeper/gamedata.bin')).write_bytes(g.d)
        (folder / 'notes.bin').write_bytes(b'no dump')
        (folder / 'gamedata-old.bin').mkdir()
        return folder

    def measure(self, g, base=None):
        chapter, numbers = accuracy.measure(self.game, self.folder, bytes(g.d), base)
        return chapter, tuple(numbers[n] for n in accuracy.NUMBERS)

    def test_a_save_that_is_only_a_state(self):
        for args, chapter in ((('--after', '0'), 1), (('--after', '1'), 1), (('--at', 'ch5-step03'), 5),
                              (('--after', '13.3'), 13)):
            with self.subTest(args):
                self.assertEqual(self.measure(self.save(*args)), (chapter, (100, 100)))

    def test_what_each_number_sees(self):
        g = self.save('--after', '5')
        have = accuracy.flags(bytes(g.d))
        for i in range(len(have)):
            g.flag(1, 60000 + i, 1)                         # as much again that the player did besides
        self.assertEqual(self.measure(g), (5, (100, 50)))
        g = self.save('--after', '5')
        scene = next(i for bits, i in sorted(have) if bits == 1 and i >= DT.K.SCENE_SEEN)
        g.flag(1, scene, 0)                                 # a scene the player did not see
        _, (matched, reproduced) = self.measure(g)
        self.assertEqual((round(matched, 6), reproduced), (round(100 - 100 / len(have), 6), 100))

    def test_base(self):
        """What a new game holds is not counted, and stays in the save the state goes into."""
        new, g = DT.CT.FakeGame(), self.save('--after', '5')
        for i in range(500):
            new.flag(1, 60000 + i, 1)
            g.flag(1, 60000 + i, 1)
        self.assertEqual(self.measure(g, bytes(new.d)), (5, (100, 100)))
        self.assertLess(self.measure(g)[1][1], 100)
        for i in range(len(accuracy.flags(bytes(g.d))) - 500):
            g.flag(1, 61000 + i, 1)                         # as much as the state gives, besides
        self.assertEqual(self.measure(g, bytes(new.d)), (5, (100, 50)))

    def test_the_prologue_is_not_measured(self):
        g = self.save('--after', '0')
        g.flag(16, 1, 6)
        self.assertIsNone(accuracy.measure(self.game, self.folder, bytes(g.d), None))
        code, out = self.run_main(self.player('early', g))
        self.assertEqual(code, 1)
        self.assertIn('not measured, in the prologue: 1\n', out)

    def test_table_of_two_players(self):
        """The same bytes count once; two jobs print what one does; nothing names a player."""
        one, two = self.save('--after', '1'), self.save('--after', '5')
        rest = DT.CT.FakeGame()
        rest.d[:] = two.d
        for i in range(len(accuracy.flags(bytes(two.d)))):
            rest.flag(1, 60000 + i, 1)
        args = self.player('first', one, two, one), self.player('second', rest)
        code, out = self.run_main(*args)
        self.assertEqual(code, 0)
        self.assertEqual(out.splitlines(), ['| chapters | players | saves | matched | reproduced |',
                                            '|---|---|---|---|---|',
                                            '| 1 to 5 | 2 | 3 | 100.0% (100.0 to 100.0) | '
                                            '75.0% (50.0 to 100.0) |', 'left out, the same bytes as another: 1'])
        self.assertEqual(self.run_main(*args, '--jobs', '99', pool=self.pool(3)), (code, out))

    def pool(self, jobs):
        """Threads in the place of processes, which would not have what the fake game replaces in this one. They start
        with nothing set up, as a process does."""
        def make(workers, initializer, initargs):
            self.assertEqual(workers, jobs)
            accuracy._worker.clear()
            held.apply = self.apply
            return ThreadPoolExecutor(1, initializer=initializer, initargs=initargs)
        return make

    def test_what_goes_to_another_process(self):
        """All of it can be sent there, which the threads of the other tests don't need."""
        for x in accuracy.start, accuracy.work, ('folder', b'base', True):
            self.assertEqual(pickle.loads(pickle.dumps(x)), x)

    def test_as_many_jobs_as_windows_takes(self):
        folder = self.player('many', *(self.save('--after', '1') for _ in range(2)))
        with mock.patch.object(accuracy, 'MOST_JOBS', 2), mock.patch.object(accuracy, 'dumps', lambda paths: (
                [(1, (folder / 'gamedata-world-1.bin').read_bytes())] * 3, 0)):
            self.assertEqual(self.run_main(folder, '--jobs', '64', pool=self.pool(2))[0], 0)

    def test_the_chapters_of_each_line(self):
        _, out = self.run_main(self.player('late', self.save('--after', '11'), self.save('--after', '13.3')))
        self.assertEqual([x.split('|')[1] for x in out.splitlines()[2:]], [' 10 to 12 ', ' 13 '])

    def test_a_save_that_is_refused(self):
        """It is named by its player's number, and the others are measured."""
        g = self.save('--after', '1')
        short = self.dir / DT.NAME
        short.write_bytes(g.d[:5000])
        code, out = self.run_main(short, self.player('whole', g))
        self.assertEqual(code, 0)
        self.assertIn('| 1 to 5 | 1 | 1 |', out)
        self.assertIn('not measured, a save of player 1: 5000 bytes', out)
        self.assertNotIn(DT.NAME, out)

    def test_a_save_that_fails(self):
        """A mistake of ours in one save does not cost the others."""
        bad, good = self.save('--after', '1'), self.save('--after', '2')
        measure = accuracy.measure

        def failing(game, folder, d, base):
            if d == bytes(bad.d):
                raise KeyError('text of the save')
            return measure(game, folder, d, base)
        with mock.patch.object(accuracy, 'measure', failing):
            code, out = self.run_main(self.player('fails', bad), self.player('holds', good))
        self.assertEqual(code, 0)
        self.assertIn('| 1 to 5 | 1 | 1 |', out)
        self.assertIn('not measured, a save of player 1: failed with KeyError\n', out)

    def test_a_process_that_is_stopped(self):
        folder = self.player('stopped', self.save('--after', '1'), self.save('--after', '2'))
        with mock.patch.object(ThreadPoolExecutor, 'map', side_effect=BrokenProcessPool()):
            self.assertEqual(self.run_main(folder, '--jobs', '2', pool=self.pool(2)), (2, ''))

    def test_bad_arguments(self):
        empty = self.dir / 'empty'
        empty.mkdir()
        g = self.save('--after', '1')
        one = self.player('one', g)
        for name, data in (DT.NAME + '0', b''), (DT.NAME + 'f', b'\xff' * len(g.d)), (DT.NAME + '1', g.d):
            (self.dir / name).write_bytes(data)
        for args, text in (((empty,), 'player 1: no dumps'), ((one, self.dir / (DT.NAME + 'none')), 'player 2: '),
                           ((empty, '--jobs', '0'), '--jobs: 1 or more'),
                           ((one, '--base', self.dir / (DT.NAME + 'none')), '--base: '),
                           ((one, '--base', self.dir / (DT.NAME + '0')), '--base: not a whole'),
                           ((one, '--base', self.dir / (DT.NAME + 'f')), '--base: not a save of a new game'),
                           ((one, '--base', self.dir / (DT.NAME + '1')), '--base: not a save of a new game')):
            with self.subTest(text), contextlib.redirect_stderr(io.StringIO()) as err:
                with self.assertRaises(SystemExit):
                    accuracy.main(['--game', str(self.folder), *map(str, args)])
                self.assertIn(text, err.getvalue())
                self.assertNotIn(DT.NAME, err.getvalue())

    def test_without_what_comes_from_real_saves(self):
        """--no-held: the values of held.py are not in the state, so a save that has them shows it."""
        folder = self.player('held', self.save('--after', '5'), self.save('--after', '6'))
        code, out = self.run_main(folder, '--no-held')
        self.assertEqual(out.splitlines()[-1][:16], 'without held.py:')
        reproduced = float(out.splitlines()[-2].split('|')[5].strip(' %'))
        self.assertLess(reproduced, 100)
        self.assertEqual(self.run_main(folder, '--no-held', '--jobs', '2', pool=self.pool(2)), (code, out))
        held.apply = self.apply
        self.assertIn('100.0%', self.run_main(folder)[1].splitlines()[-1].split('|')[5])


if __name__ == '__main__':
    unittest.main()
