"""runtime/state_log.c through tests/state_log_check.c, read back with tools/state_log.py: the summary line, the
state-store lines (deflate, CRC, base62 in parts under the log's line length), the load snapshot waiting for the game
clock, where full snapshots are written and where only summaries (saves, timers; nothing while idle), the state-change
lines (gathered per FLUSH_MS, applied after a snapshot, the chain from the load alone, the cap per look with its
follow-up snapshot, the snapshot before the crash ring overflows, a value that changes too often muted and written
before each summary, two such values on one mute slot, a muted value written once still and its mute ending),
crash.txt in main.c's layout read alone (with more changes since its snapshot than one look holds), --at crash on the
log, a damaged line skipped for an older snapshot, a bug report zip, a line version this tool doesn't read, and the
XCX_DEV_STATE file. No game files.

    python tests/state_log_test.py        (needs clang: MSYS2 UCRT64, or XCX_CLANG=<path to clang>; it skips without
                                           one, unless XCX_REQUIRE_CLANG=1, as on CI, makes that a failure)
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import state_log  # noqa: E402


def clang():
    # XCX_CLANG may be a path or a name on PATH (CI's Linux job gives just 'clang')
    found = shutil.which(os.environ.get('XCX_CLANG', '')) or os.environ.get('XCX_CLANG') or shutil.which('clang') or \
        ('C:/msys64/ucrt64/bin/clang.exe' if os.name == 'nt' else None)
    return found if found and Path(found).is_file() else None


class StateLog(unittest.TestCase):
    out = None

    @classmethod
    def setUpClass(cls):
        cc = clang()
        if not cc:
            return
        work = ROOT / 'build' / 'test' / 'state_log'
        work.mkdir(parents=True, exist_ok=True)
        exe = work / ('state_log_check.exe' if os.name == 'nt' else 'state_log_check')
        env = dict(os.environ)
        if os.name == 'nt':
            env['PATH'] = str(Path(cc).parent) + os.pathsep + env.get('PATH', '')
        subprocess.run([cc, '-O1', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                        '-Wno-bitwise-instead-of-logical',   # Ubuntu's clang on runtime/simd_fp.h (through host.h)
                        '-I', str(ROOT / 'runtime'), str(ROOT / 'tests' / 'state_log_check.c'),
                        str(ROOT / 'runtime' / 'mod_zip.c'), '-o', str(exe)], check=True, env=env)
        r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
        if r.returncode:
            raise AssertionError('state_log_check: exit %d\n%s%s' % (r.returncode, r.stdout, r.stderr))
        lines = r.stdout.splitlines()
        cls.expect = {}
        for l in lines:
            if l.startswith('expect '):
                k, _, v = l[7:].partition(' ')
                cls.expect.setdefault(k, []).append(v)
        lines = [l for l in lines if not l.startswith('expect ')]
        cut, cut2, cut3 = (lines.index('=== crash.txt'), lines.index('=== crash-loading.txt'),
                           lines.index('=== crash-load-failed.txt'))
        cls.out, cls.log, cls.crash = lines, lines[:cut], lines[cut + 1:cut2]
        cls.crash_loading, cls.crash_load_failed = lines[cut2 + 1:cut3], lines[cut3 + 1:]

    def setUp(self):
        if self.out is None:
            if os.environ.get('XCX_REQUIRE_CLANG'):   # CI: a skip would be a pass that tested nothing
                self.fail('no clang (XCX_CLANG)')
            self.skipTest('no clang')

    def check_state(self, st, after):
        e = self.expect
        j = st.to_json()
        self.assertEqual(j['story'], int(e['story_after' if after else 'story'][0]))
        self.assertEqual(j['flight'], int(e['flight'][0]))
        self.assertEqual(j['funds'], int(e['funds'][0]))
        self.assertEqual(j['division'], int(e['division'][0]))
        self.assertEqual(','.join(map(str, j['party'])), e['party'][0])
        self.assertEqual(','.join(map(str, j['accepted'])), e['accepted'][0])
        self.assertEqual(st.live['map'], e['map'][0])
        self.assertEqual(st.live['minutes'], int(e['minutes'][0]))
        for m in e['mission']:
            i, v = map(int, m.split())
            self.assertEqual(st.value(2, i), v, 'mission %d' % i)
        for m in e['value']:
            k, v = m.split()
            bits, i = map(int, k.split(':'))
            self.assertEqual(st.value(bits, i), int(v), k)
        chars = {k: (lv, exp) for k, lv, exp, _, _ in st.characters()}
        for m in e['level']:
            k, lv = map(int, m.split())
            self.assertEqual(chars[k][0], lv)
        k, exp = map(int, e['exp'][0].split())
        self.assertEqual(chars[k][1], exp)

    def t(self, name):
        return float(self.expect[name][0])

    def full_snapshots(self, lines):
        """(why, t) of each full snapshot's first store line."""
        return [(m.group(6), float(m.group(7))) for m in map(state_log.STORE_RE.search, lines)
                if m and m.group(3) == '1']

    def test_lines_fit_the_log(self):
        for l in self.log:
            self.assertLess(len(l), 2000, l[:80])
        stores = [l for l in self.log if l.startswith('[host] state-store: v')]
        self.assertTrue(any(' 1/' in l for l in stores) and any(re.search(r' 2/\d', l) for l in stores),
                        'the store comes in more than one part')
        self.assertTrue(all(re.fullmatch(r'\[host\] state-store: v1 \d+ [0-9a-f]{8} \d+/\d+ [0-9A-Za-z]+ '
                                         r'\(\w[\w ]*, t=[\d.]+\)', l) for l in stores), 'base62 only, one word')

    def test_summary_line(self):
        load = next(l for l in self.log if '] state: ' in l)
        self.assertEqual(load[:load.index(' (load, t=')],
                         '[host] state: story 8023, map ma9990, pos -3853 96 6239, time 13:58, Cross Lv 30 class 1 '
                         'rank 10, party 11,12,14, funds 97220, division 4, accepted 3, flight 1')

    def test_load_waits_for_the_world(self):
        first = next(l for l in self.log if '] state' in l)
        t = float(re.search(r't=([\d.]+)\)$', first).group(1))
        self.assertGreater(t, self.t('t_noworld'), 'the store was quiet before the clock ran: no snapshot yet')
        self.assertIn('(load, t=', first)

    def test_full_snapshots_where_they_belong(self):
        # the load, the look past CHANGE_MAX, the ring about to overflow, the 5th save, the full timer (a change after
        # half an hour), the report; saves 1 to 4 are summaries only, and the idle half hour writes nothing
        self.assertEqual([w for w, _ in self.full_snapshots(self.log)],
                         ['load', 'changes', 'changes', 'save', 'timer', 'bug report', 'load', 'bug report', 'load',
                          'load', 'bug report'])
        ring = [t for w, t in self.full_snapshots(self.log) if w == 'changes'][1]
        self.assertTrue(self.t('t_changes') < ring <= self.t('t_ring'), 'the ring snapshot')
        saves = [l for l in self.log if re.search(r'\] state: .*\(save, t=', l)]
        self.assertEqual(len(saves), 5)
        quiet = [l for l in self.log if (lambda m: m and self.t('t_save5') < float(m.group(1)) < self.t('t_idle'))(
            re.search(r't=([\d.]+)', l))]
        self.assertEqual(quiet, [], 'nothing while the game is idle')

    def test_snapshot_and_changes(self):
        st = state_log.parse(self.log, 't=%.1f' % self.t('t_play'))   # the load snapshot and the play after it
        self.assertEqual(st.why, 'load')
        self.check_state(st, after=True)
        i, v = map(int, self.expect['mission_after'][0].split())
        self.assertEqual(st.value(2, i), v)
        _, v = self.expect['value_after'][0].split()
        self.assertEqual(st.value(8, 9), int(v), 'a muted value stops at its last logged value')
        self.assertTrue(any('8:9 changes often, no longer logged' in l for l in self.log))
        line = next(l for l in self.log if '2:5000 0>1' in l)
        self.assertGreater(len(state_log.changes_in(line)), 4, 'the looks of FLUSH_MS gathered into one line')

    def test_save_writes_the_muted_value(self):
        st = state_log.parse(self.log, 't=%.1f' % self.t('t_save1'))
        self.assertEqual(st.why, 'load', 'a save writes a summary, not a snapshot')
        k, v = self.expect['value_saved'][0].split()
        self.assertEqual(st.value(8, 9), int(v), 'the muted value as of the save')

    def test_change_cap_brings_a_snapshot(self):
        left = int(self.expect['left_out'][0])
        cap = next(l for l in self.log if '%d more values changed in this look, not logged' % left in l)
        ct = float(re.search(r't=([\d.]+)', cap).group(1))
        logged = sum(1 for l in self.log for c in state_log.changes_in(l) if c[0] == ct)
        self.assertEqual(logged, int(self.expect['change_max'][0]))
        st = state_log.parse(self.log, 't=%.1f' % self.t('t_changes'))
        self.assertEqual(st.why, 'changes')
        self.assertTrue(all(st.value(1, 1000 + i) == 1 for i in range(100)), 'every value, logged or not')

    def test_chain_without_the_middle_snapshots(self):
        # the changes alone carry the state from the load through summaries and saves: drop the "changes" snapshots
        # and the 5th save's, and the load plus the changes still give the state before the half hour (but for the
        # values the capped look left out)
        drop = {t for w, t in self.full_snapshots(self.log) if w in ('changes', 'save')}
        lines = [l for l in self.log
                 if not (l.startswith('[host] state-store: ') and float(re.search(r't=([\d.]+)\)$', l).group(1)) in drop)]
        st = state_log.parse(lines, 't=%.1f' % self.t('t_save5'))
        self.assertEqual(st.why, 'load')
        self.check_state(st, after=True)
        i, v = map(int, self.expect['mission_final'][0].split())
        self.assertEqual(st.value(2, i), v)
        k, v = self.expect['value_final'][0].split()
        self.assertEqual(st.value(8, 9), int(v), 'muted, then written before each summary')
        self.assertEqual(st.value(1, 1000), 1)
        self.assertEqual(st.value(1, 1099), 0, 'left out by the cap: only its snapshot had it')
        self.assertEqual(st.value(1, 20000), 1, 'the changes before the ring snapshot')

    def test_mute_ends(self):
        self.assertTrue(any(re.search(r' 8:9 \d+>11\b', l) for l in self.log), 'a minute still, then logged again')
        st = state_log.parse(self.log, 't=%.1f' % self.t('t_busy'))
        k, v = self.expect['value_unmuted'][0].split()
        self.assertEqual(st.value(8, 9), int(v))

    def test_two_timers_on_one_slot(self):
        # both are muted, and once still a minute each one's last value is written as a change
        a, b = self.expect['collide'][0].split()
        for k in (a, b):
            self.assertTrue(any('%s changes often, no longer logged' % k in l for l in self.log), k)
        st = state_log.parse(self.log, 't=%.1f' % (self.t('t_report') - 1))
        for m in self.expect['value_still']:
            k, v = m.split()
            bits, i = map(int, k.split(':'))
            self.assertTrue(any(re.search(r' %s \d+>%s\b' % (k, v), l) for l in self.log), 'the still value, %s' % k)
            self.assertEqual(st.value(bits, i), int(v), k)

    def test_busy_look_with_the_clock_stood(self):
        # a busy look in play is taken for a load; with a timer ticking and the clock still (Day length 0) the load
        # snapshot still comes, LOAD_MAX_LOOKS after it, and a bug report meanwhile is answered at once
        busy, end = self.t('t_busy'), self.t('t_busy_load')
        snaps = [(w, t) for w, t in self.full_snapshots(self.log) if busy <= t <= end]
        self.assertEqual([w for w, _ in snaps], ['bug report', 'load'])
        self.assertLessEqual(snaps[0][1], self.t('t_report_pending'), 'the report did not wait for the load')
        self.assertLessEqual(snaps[1][1] - busy, 15.5, 'the load snapshot within 15 s')
        st = state_log.parse(self.log, 't=%.1f' % end)
        self.assertEqual(st.why, 'load')
        k, v = self.expect['value_busy'][0].split()
        bits, i = map(int, k.split(':'))
        self.assertEqual(st.value(bits, i), int(v))

    def test_busy_look_with_the_clock_running(self):
        busy = self.t('t_busy2')
        snaps = [(w, t) for w, t in self.full_snapshots(self.log) if busy <= t < self.t('t_busy2_end')]
        self.assertEqual([w for w, _ in snaps], ['load'])
        self.assertLessEqual(snaps[0][1] - busy, 2.5, 'a ticking timer does not hold the load snapshot up')

    def test_store_gone_restarts_the_wait(self):
        back = self.t('t_store_back')
        snaps = [(w, t) for w, t in self.full_snapshots(self.log) if self.t('t_busy2_end') <= t < self.t('t_store_back_end')]
        self.assertEqual([w for w, _ in snaps], ['load'], 'the wait before the store went has no snapshot')
        self.assertGreaterEqual(snaps[0][1] - back, 14.0, 'the new store waits its own 15 s')

    def test_failed_load_snapshot(self):
        # the crash block taken while the load snapshot fails still says a load began, and the log's reader says a
        # later snapshot failed
        self.assertTrue(any(l.startswith('state-loading:') for l in self.crash_load_failed), self.crash_load_failed[:3])
        back = self.t('t_store_back')
        failed = [l for l in self.log if 'state-store: not written' in l
                  and float(re.search(r't=([\d.]+)\)$', l).group(1)) > back]
        self.assertTrue(failed)
        ft = float(re.search(r't=([\d.]+)\)$', failed[0]).group(1))
        st = state_log.parse(self.log, 't=%.1f' % (ft + 0.1))
        self.assertTrue(any('not written' in n for n in st.notes), st.notes)

    def test_crash_while_loading(self):
        # taken after the bug report answered during the wait: the snapshot shown is from during the load, so the
        # block has no "from before it" line
        self.assertFalse(any(l.startswith('state-loading:') for l in self.crash_loading), self.crash_loading[:3])
        st = state_log.parse(self.crash_loading)
        self.assertEqual(st.why, 'bug report', 'the snapshot taken during the wait')
        self.assertGreater(st.t, self.t('t_busy'))
        # taken while the load's own snapshot fails: the snapshot shown is from before the load, and the block and the
        # reader say so
        loading = 'state-loading: a load (or a burst of changes as large as one) began at t=%.1f' % self.t('t_store_back')
        self.assertTrue(any(l.startswith(loading) for l in self.crash_load_failed), self.crash_load_failed[:3])
        st = state_log.parse(self.crash_load_failed)
        self.assertTrue(st.notes and st.notes[0].startswith('state-loading:'), 'the reader passes the note on')

    def test_failed_snapshot_is_tried_again(self):
        line = next(l for l in self.log if 'state-store: not written (deflate failed' in l)
        failed = float(re.search(r't=([\d.]+)\)$', line).group(1))
        self.assertLessEqual(failed, self.t('t_failed'))
        after = [(w, t) for w, t in self.full_snapshots(self.log) if failed - 0.5 <= t < self.t('t_retried')]
        self.assertEqual(len(after), 1, after)
        self.assertEqual(after[0][0], 'bug report', 'the retry keeps its reason')
        self.assertLessEqual(after[0][1] - failed, 1.5, 'tried again after a second')

    def test_snapshot_alone(self):
        st = state_log.parse([l for l in self.log if 'state-change' not in l], 't=%.1f' % self.t('t_load'))
        self.check_state(st, after=False)

    def test_damaged_line_falls_back(self):
        lines = list(self.log)
        last = max(i for i, l in enumerate(lines) if 'state-store: v1' in l and ' 1/' in l)
        lines[last] = re.sub(r'(\d+/\d+ )([0-9A-Za-z])', lambda m: m.group(1) + ('0' if m.group(2) != '0' else '1'),
                             lines[last], count=1)
        st = state_log.parse(lines)
        self.assertEqual(st.t, self.full_snapshots(self.log)[-2][1],
                         'the last snapshot is damaged: the one before and the changes after it')
        self.check_state(st, after=True)

    def test_crash_txt_alone(self):
        summary = next(l for l in self.crash if l.startswith('state: '))
        self.assertTrue(summary.endswith(')') and 'flight 1' in summary, summary)
        self.assertEqual(len(summary[len('state: '):]), int(self.expect['crash_summary_len'][0]))
        k, v = self.expect['value_end'][-1].split()
        i, m = map(int, self.expect['mission_crash'][0].split())
        for at in ('last', 'crash'):
            st = state_log.parse(self.crash, at)
            self.assertEqual(st.why, 'bug report', at)
            self.check_state(st, after=True)
            self.assertEqual(st.value(8, 9), int(v), "the block's changes from before its snapshot are not applied")
            self.assertEqual(st.value(2, i), m, 'a change still waiting for its line is in the block')
            k2, v2 = self.expect['value_crash'][0].split()
            b2, i2 = map(int, k2.split(':'))
            self.assertEqual(st.value(b2, i2), int(v2), 'every change since the snapshot, more than the cap of one look')
            self.assertEqual(st.value(2, 1), 0, 'the log tail before the block is not read')

    def test_at_crash_on_the_log(self):
        st = state_log.parse(self.log + ['[host] state-change: t=9999.0 2:3957 1>2'], 'crash')
        self.assertEqual(st.value(2, 3957), 1, 'nothing after the FATAL line')
        self.assertEqual(st.why, 'bug report')

    def test_other_line_version(self):
        lines = [l.replace('state-store: v1 ', 'state-store: v2 ') for l in self.log]
        with self.assertRaises(SystemExit) as e:
            state_log.parse(lines)
        self.assertIn('v2', str(e.exception))

    def test_zip_and_files(self):
        with tempfile.TemporaryDirectory() as d:
            d = Path(d)
            z = d / 'bug-report.zip'
            with zipfile.ZipFile(z, 'w') as f:
                f.writestr('logs/xcx.log', '\n'.join(self.log) + '\n')
                f.writestr('crash.txt', '\n'.join(self.crash) + '\n')
            self.assertEqual([n for _, n in state_log.read_inputs(z, 'last')],
                             ['bug-report.zip:logs/xcx.log', 'bug-report.zip:crash.txt'])
            self.assertEqual(state_log.read_inputs(z, 'crash')[0][1], 'bug-report.zip:crash.txt')
            z2 = d / 'old-crash.zip'   # a crash.txt with no state block (an older run): the log answers
            old_crash = [l for l in self.crash if not l.startswith(('state', 'Game state'))]
            with zipfile.ZipFile(z2, 'w') as f:
                f.writestr('logs/xcx.log', '\n'.join(self.log) + '\n')
                f.writestr('crash.txt', '\n'.join(old_crash) + '\n')
            self.assertEqual(state_log.main([str(z2), '--at', 'crash']), 0)
            ds, js, sb = d / 'state.txt', d / 'state.json', d / 'store.bin'
            self.assertEqual(state_log.main([str(z), '--dev-state', str(ds), '--json', str(js), '--store', str(sb)]), 0)
            self.assertEqual(sb.stat().st_size, state_log.STORE_SIZE)
            text = ds.read_text(encoding='utf-8')
            self.assertIn('scenario=%s\n' % self.expect['story_after'][0], text)
            for q in self.expect['accepted'][0].split(','):
                self.assertIn('accept=%s\n' % q, text)
            for m in self.expect['mission']:
                i, v = m.split()
                self.assertIn('flag:2:%s=%s\n' % (i, v), text)
            self.assertIn('"story": %s' % self.expect['story_after'][0], js.read_text(encoding='utf-8'))
        # dev_state.c takes every 2-bit value and a full accepted list: --dev-state never runs out of room
        self.assertGreaterEqual(state_log.dev_state_max(), 0x2000 + 4000 + 1)


def base62(data):
    digits, out = sorted(state_log.DIGIT, key=state_log.DIGIT.get), ''
    for (v,) in struct.iter_unpack('<I', data + bytes(-len(data) % 4)):
        out += ''.join(digits[v // 62 ** k % 62] for k in range(5, -1, -1))
    return out


def snapshot(raw, t):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    data = c.compress(raw) + c.flush()
    return 'state-store: v1 %d %08x 1/1 %s (save, t=%d)' % (len(data), zlib.crc32(data), base62(data), t)


class ReaderTest(unittest.TestCase):
    """No compiler needed."""

    def test_a_slots_upper_half_is_no_part_of_the_member(self):
        cross, empty = [0x1 | 0xE06 << 16, 5], [0, 0]
        one, two, three = [2 | 11 << 8 | 0x1306 << 16, 10], [2 | 12 << 8, 10], [2 | 5 << 8 | 0xFF00 << 16, 10]
        for slots, party in ((empty * 3, []), (one + two + empty, [11, 12]), (one + two + three, [11, 12, 5])):
            records = {state_log.PARTY: struct.pack('<8I', *cross, *slots)}
            st = state_log.State(bytearray(state_log.STORE_SIZE), records, {}, 'load', 1.0, [])
            self.assertEqual(st.party(), party)

    def test_what_unpacks_to_too_much(self):
        """A snapshot line, a file in a zip and the lines of a log, each past its limit."""
        raw = state_log.MAGIC + struct.pack('<I', state_log.STORE_SIZE) + bytes(state_log.STORE_SIZE)
        good, huge = snapshot(raw, 1), snapshot(raw + bytes(state_log.PAYLOAD_MAX), 2)
        self.assertEqual(state_log.parse([good, huge]).t, 1, 'the one before it stands in')
        with self.assertRaises(SystemExit):
            state_log.parse([huge])
        with tempfile.TemporaryDirectory() as d:
            log, z = Path(d) / 'xcx.log', Path(d) / 'r.zip'
            text = 'other\n' * 50 + good + '\n'
            log.write_text(text, encoding='utf-8')
            with zipfile.ZipFile(z, 'w') as f:
                f.writestr('logs/xcx.log', text)
            for path in log, z:
                self.assertEqual(state_log.read_inputs(path, 'last')[0][0], [good], 'only the lines of the state')
                with mock.patch.object(state_log, 'KEPT_MAX', len(good)), self.assertRaises(state_log.Refused):
                    state_log.read_inputs(path, 'last')
            with mock.patch.object(state_log, 'FILE_MAX', len(text) - 1), self.assertRaises(state_log.Refused):
                state_log.read_inputs(z, 'last')
            with zipfile.ZipFile(z, 'w', zipfile.ZIP_BZIP2) as f:
                f.writestr('logs/xcx.log', text)
            with self.assertRaises(state_log.Refused):
                state_log.read_inputs(z, 'last')
            log.write_text('state-change: t=2.0' + ' 1:1 0>1' * 5000, encoding='utf-8')
            self.assertLessEqual(max(map(len, state_log.read_inputs(log, 'last')[0][0])), state_log.LINE_MAX)
        changes = ['state-change: t=%d.0 1:5 0>1 1:6 0>1' % t for t in (2, 3)]
        with mock.patch.object(state_log, 'CHANGES_MAX', 4):
            self.assertEqual(len(state_log.parse([good, *changes]).changes), 4)
        with mock.patch.object(state_log, 'CHANGES_MAX', 3), self.assertRaises(state_log.Refused):
            state_log.parse([good, *changes])

    def test_a_crash_read_from_a_file(self):
        """The lines that say where a crash is are kept too: nothing after FATAL, and a crash.txt's block alone."""
        raw = state_log.MAGIC + struct.pack('<I', state_log.STORE_SIZE) + bytes(state_log.STORE_SIZE)
        good, change = snapshot(raw, 1), 'state-change: t=%d.0 1:%d 0>1'
        with tempfile.TemporaryDirectory() as d:
            for name, lines, found in (
                    ('xcx.log', [good, change % (2, 5), 'FATAL: stop', change % (3, 6)], [5]),
                    ('crash.txt', [good, change % (2, 8), 'FATAL: stop', 'Game state (state_log)', good,
                                   change % (3, 9)], [9])):
                path = Path(d) / name
                path.write_text('\n'.join(lines), encoding='utf-8')
                st = state_log.parse(state_log.read_inputs(path, 'crash')[0][0], 'crash')
                self.assertEqual([c[2] for c in st.changes], found, name)


if __name__ == '__main__':
    unittest.main()
