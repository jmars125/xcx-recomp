"""host.online.register_addon through the production Lua runtime, and the native intent a registered option runs."""
from pathlib import Path
import os, subprocess, tempfile, unittest

ADDON = 'host.online.register_addon{version=1,create="host",join="join"}'
REGISTER = ADDON

class Registration(unittest.TestCase):
    def run_mod(self, code, steps=(), unsupported=False, event='', second='', taken=False):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp); mods = root / 'mods'; settings = root / 'settings'; mods.mkdir(); settings.mkdir()
            (mods / 'enabled.txt').write_text('alpha\n' + ('beta\n' if second else ''))
            for owner, extra in [('alpha', code), ('beta', second)]:
                if owner == 'beta' and not second: continue
                p = mods / owner; p.mkdir()
                (p / 'mod.ini').write_text(f'id={owner}\nname={owner}\nversion=0.1.0\napi=1\nlanguage=lua55-basic-v1\nrequires=\n')
                (p / 'main.lua').write_text(
                    "return {init=function() host.settings.register{version=1,id='page',title='Page',fields={{id='flag',label='Flag',type='bool',default=false}},"
                    "actions={{id='host',label='Host'},{id='join',label='Join'}}};" + extra + " end,"
                    "events={['host.started']=function() " + event + " end,['ui.action']=function(e) local ok;local bare=host.native_ui.report('ok');if e.wait then ok=host.native_ui.report('ok',nil,e.wait) end;host.ui.status('ran '..e.action..(e.text and (' with '..e.text) or '')..(e.wait and (' wait='..e.wait..' accepted='..tostring(ok)..' bare='..tostring(bare)) or '')) end},shutdown=function() end}")
            env = os.environ.copy()
            if unsupported: env['NATIVE_TEST_UNSUPPORTED'] = '1'
            if taken: env['ADDON_TEST_TAKEN'] = '1'
            r = subprocess.run([os.environ['NATIVE_TEST_EXE'], str(mods), str(settings), *steps], env=env, capture_output=True, text=True, timeout=6)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr); self.assertEqual(r.stderr, '')
            self.assertIn('alpha closed bytes=0 callbacks=0', r.stdout)
            return r.stdout
    def test_registration_runs_option_action_without_overlay(self):
        out = self.run_mod('assert(' + REGISTER + ')', steps=('close', 'native=2', 'pump=60', 'native=3', 'pump=60'))
        self.assertIn('native 2 1', out); self.assertIn('native 3 1', out)
        self.assertIn('text=ran join', out); self.assertNotIn(' error ', out)
    def test_unbound_options_are_refused(self):
        out = self.run_mod('assert(' + REGISTER + ')', steps=('close', 'native=0', 'native=1', 'native=4', 'pump=40'))
        self.assertIn('native 0 0', out); self.assertIn('native 1 0', out); self.assertIn('native 4 0', out); self.assertNotIn('ran ', out)
    def test_register_addon_invalid_values(self):
        for call in ['create=3', 'create=""', 'create="' + 'x' * 65 + '"', 'create="a\\0b"', 'join=true', 'friends={}', 'leave=1',
                     'leave="host"', '']:   # the last two name no card
            out = self.run_mod('host.online.register_addon{version=1,' + call + '}')
            self.assertIn('alpha error init', out, call)
        out = self.run_mod('local ok,why=host.online.register_addon{version=2,create="host"};assert(not ok and why=="unsupported")')
        self.assertNotIn(' error ', out)
    def test_unsupported_build(self):
        out = self.run_mod('local ok,why=' + REGISTER + ';assert(not ok and why=="unsupported")', unsupported=True)
        self.assertNotIn(' error ', out)
    def test_only_one_owner(self):
        out = self.run_mod('assert(' + REGISTER + ')', second='local ok,why=' + REGISTER + ';assert(not ok and why=="full")')
        self.assertNotIn(' error ', out)
    def test_registration_after_init_unavailable(self):
        out = self.run_mod('', event='local ok,why=' + REGISTER + ';assert(not ok and why=="unavailable")')
        self.assertNotIn(' error ', out)
    def test_faulting_owner_gets_no_actions(self):
        out = self.run_mod('assert(' + REGISTER + ')', event='error("owner failed")', steps=('close', 'pump=40', 'native=2', 'pump=40'))
        self.assertIn('native 2 0', out); self.assertNotIn('ran ', out)
    def test_documented_snippet_registers(self):
        import re, shutil
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as tmp:
            t = Path(tmp); mods = t / 'mods'; shutil.copytree(root / 'examples/mods/hello', mods / 'hello'); (mods / 'enabled.txt').write_text('hello\n'); settings = t / 'settings'; settings.mkdir()
            snippet = re.search(r'```lua\n(.*?)```', (root / 'docs/mods/05-native-ui-hooks.md').read_text(), re.S)[1]
            source = mods / 'hello/main.lua'; source.write_text(source.read_text().replace("host.ui.status('Choose Say hello.')", snippet + "\n  host.ui.status('Choose Say hello.')"))
            r = subprocess.run([os.environ['NATIVE_TEST_EXE'], str(mods), str(settings)], capture_output=True, text=True, timeout=6)
            self.assertEqual(r.returncode, 0, r.stdout + r.stderr); self.assertEqual(r.stderr, ''); self.assertNotIn(' error ', r.stdout)
    def test_report_needs_an_open_wait(self):
        # A report settles a wait that is open. None is open at start, so the owner's answers are refused (false, no error).
        out = self.run_mod('assert(' + REGISTER + ')', event='assert(host.native_ui.report("ok")==false);assert(host.native_ui.report("failed")==false);assert(host.native_ui.report("ok",nil,1)==false)')
        self.assertNotIn(' error ', out)
    def test_action_carries_the_wait_and_the_report_hands_it_back(self):
        both = 'assert(' + ADDON + ')'
        out = self.run_mod(both, steps=('close', 'wait=begin', 'addon=create', 'pump=60', 'wait=result'))   # the action's event has the wait number
        self.assertIn('wait begin 1', out); self.assertIn('text=ran host wait=1 accepted=true', out); self.assertIn('wait result 1', out)
        out = self.run_mod(both, steps=('close', 'wait=begin', 'addon=join', 'pump=60', 'wait=result'))
        self.assertIn('text=ran join wait=1 accepted=true', out); self.assertIn('wait result 1', out)
        # A new wait opened before the action runs: its answer, carrying the old number, is refused and settles nothing.
        out = self.run_mod(both, steps=('close', 'wait=begin', 'addon=create', 'wait=begin', 'pump=60', 'wait=result'))
        self.assertIn('text=ran host wait=1 accepted=false', out); self.assertIn('wait result 0', out)
        out = self.run_mod(both, steps=('close', 'wait=begin', 'addon=create', 'wait=end', 'pump=60', 'wait=result'))   # the wait closed meanwhile
        self.assertIn('text=ran host wait=1 accepted=false', out); self.assertIn('wait result 0', out)
        out = self.run_mod(both, steps=('close', 'addon=create', 'pump=60'))   # no wait open: the action has no wait to carry
        self.assertIn('text=ran host', out); self.assertNotIn('wait=', out)
        out = self.run_mod('assert(' + ADDON.replace('create="host"', 'friends="host",create="host"') + ')', steps=('close', 'wait=begin', 'addon=friends', 'pump=60', 'wait=result'))   # friends has no wait
        self.assertIn('text=ran host', out); self.assertNotIn('wait=1', out); self.assertIn('wait result 0', out)
    def test_report_without_the_wait_is_refused(self):
        # The action runs host.native_ui.report('ok') with no number first, then with e.wait: the bare one is false while the wait is open
        # and settles nothing, the numbered one is accepted.
        both = 'assert(' + ADDON + ')'
        out = self.run_mod(both, steps=('close', 'wait=begin', 'addon=create', 'pump=60', 'wait=result'))
        self.assertIn('wait=1 accepted=true bare=false', out); self.assertIn('wait result 1', out)
    def test_report_rejects_a_bad_wait(self):
        for call in ('report("ok", nil, 0)', 'report("ok", nil, -1)', 'report("ok", nil, "1")', 'report("ok", nil, 1.5)', 'report("ok", nil, 4294967296)'):
            out = self.run_mod('assert(' + REGISTER + ')', event='host.native_ui.' + call)
            self.assertIn('alpha error event', out, call)
    def test_report_refuses_other_mods(self):
        out = self.run_mod('assert(' + REGISTER + ')', second='assert(host.native_ui.report("ok")==false)')
        self.assertNotIn(' error ', out)
        out = self.run_mod('assert(host.native_ui.report("ok")==false)')  # no registration: nothing to answer
        self.assertNotIn(' error ', out)
    def test_report_rejects_bad_values(self):
        for value in ('"maybe"', '3', 'nil'):
            out = self.run_mod('assert(' + REGISTER + ')', event='host.native_ui.report(' + value + ')')
            self.assertIn('alpha error event', out, value)
        # A failure may carry the text of the message window: 1 to 75 printable ASCII characters (a newline is allowed), only with "failed".
        for call in ('report("failed", "")', 'report("ok", "text")', 'report("failed", 7)', 'report("failed", "bad\\1text")',
                     'report("failed", "' + 'a' * 76 + '")'):
            out = self.run_mod('assert(' + REGISTER + ')', event='host.native_ui.' + call)
            self.assertIn('alpha error event', out, call)
        for call in ('report("failed", "Second test text.")', 'report("failed", "Line one\\nLine two")', 'report("failed", "' + 'a' * 75 + '")'):
            out = self.run_mod('assert(' + REGISTER + ')', event='host.native_ui.' + call)
            self.assertNotIn('alpha error event', out, call)
    def test_report_details_and_details_status(self):
        det = 'assert(host.online.register_addon{version=1,create="host",join="join",details={start="host"}})'
        for call in ('report("ok",{passcode="bad code!"},1)', 'report("ok",{passcode=7},1)', 'report("ok",{passcode="' + 'a' * 65 + '"},1)', 'report("ok",{passcode=""},1)',
                     'report("ok",{mode="other"},1)', 'report("ok",{mode=1},1)', 'report("ok",{field="1234567"},1)', 'report("ok",{field=3},1)', 'report("ok",{label=""},1)',
                     'report("ok",{label="12345678901234"},1)', 'report("ok",{status="123456789"},1)', 'report("ok",{status="caf\\195\\169"},1)',
                     'report("ok",{},0)', 'report("ok",{},"1")', 'details_status("")', 'details_status(7)', 'details_status("123456789")'):
            out = self.run_mod(det, event='host.native_ui.' + call); self.assertIn('alpha error event', out, call)
        # Valid details with no wait open are refused (false), and not an error; the failure form takes no details table.
        for call in ('report("ok",{passcode="ABC-123",mode="created",field="ABC",label="Players:",status="1 / 4"},1)', 'report("ok",{mode="in_squad"},1)', 'report("ok",{},1)'):
            out = self.run_mod(det, event='assert(host.native_ui.' + call + '==false)'); self.assertNotIn(' error ', out, call)
        out = self.run_mod(det, event='host.native_ui.report("failed",{},1)'); self.assertIn('alpha error event', out)
        # details_status is the owner's, and only for an add-on registered with details.
        out = self.run_mod(det, event='assert(host.native_ui.details_status("2 / 4")==true)'); self.assertNotIn(' error ', out)
        out = self.run_mod('assert(' + ADDON + ')', event='assert(host.native_ui.details_status("2 / 4")==false)'); self.assertNotIn(' error ', out)
        out = self.run_mod(det, second='assert(host.native_ui.details_status("2 / 4")==false);assert(host.native_ui.report("ok",{},1)==false)'); self.assertNotIn(' error ', out)
    def test_toast_validates_text_and_owner(self):
        # host.native_ui.toast(text): 1 to 46 printable ASCII characters on one line; a bad text is a Lua error.
        for call in ('toast("")', 'toast(7)', 'toast("two\\nlines")', 'toast("bad\\1text")', 'toast("' + 'a' * 47 + '")'):
            out = self.run_mod('assert(' + REGISTER + ')', event='host.native_ui.' + call)
            self.assertIn('alpha error event', out, call)
        for call in ('toast("Starting a squad...")', 'toast("[ST:col p1=red ]Oops")', 'toast("' + 'a' * 46 + '")'):
            out = self.run_mod('assert(' + REGISTER + ')', event='host.native_ui.' + call)
            self.assertNotIn('alpha error event', out, call)
    def test_register_addon_registers_the_addon(self):
        out = self.run_mod('assert(' + REGISTER + ')')
        self.assertIn('addon registered=1 calls=1 name=alpha name_len=5 options=24 ', out)   # create and passcode
        self.assertIn('create=1 join=1 friends=1 leave=1', out); self.assertIn('alpha online add-on accepted', out); self.assertNotIn(' error ', out)
        every = 'host.online.register_addon{version=1,friends="join",create="host",join="join",leave="host"}'
        self.assertIn('options=28 ', self.run_mod('assert(' + every + ')'))   # friends, create and passcode
        self.assertIn('options=4 ', self.run_mod('assert(host.online.register_addon{version=1,friends="join"})'))
        out = self.run_mod('assert(' + ADDON + ')')   # one registration
        self.assertIn('addon registered=1 calls=1 ', out)
    def test_no_register_addon_registers_no_addon(self):
        for call in ('',):
            out = self.run_mod(call)
            self.assertIn('addon registered=0 calls=0', out, call); self.assertNotIn('online add-on', out, call); self.assertNotIn(' error ', out, call)
        out = self.run_mod('local ok,why=' + REGISTER + ';assert(not ok and why=="unsupported")', unsupported=True)   # a refused registration offers nothing
        self.assertIn('addon registered=0 calls=0', out)
    def test_details_and_start_register_through_the_addon(self):
        base = 'host.online.register_addon{version=1,create="host",join="join",%s}'
        out = self.run_mod('assert(' + base % 'details={start="host"}' + ')', steps=('close', 'addon=start', 'pump=60'))
        self.assertIn('flags=1 start=1', out); self.assertIn('addon start 1', out); self.assertIn('text=ran host', out); self.assertNotIn(' error ', out)
        out = self.run_mod('assert(' + base % 'details={}' + ')', steps=('close', 'addon=start', 'pump=40'))   # a details screen with no Start button of the mod's
        self.assertIn('flags=1 start=0', out); self.assertIn('addon start 0', out); self.assertNotIn('ran ', out)
        out = self.run_mod('assert(' + ADDON + ')')   # no details: flags 0, no start handler
        self.assertIn('flags=0 start=0', out)
        for call in ('details=true', 'details=3', 'details={start=3}', 'details={start=""}', 'details={start="' + 'x' * 65 + '"}', 'details={start="a\\0b"}'):
            out = self.run_mod('host.online.register_addon{version=1,create="host",' + call + '}')
            self.assertIn('alpha error init', out, call); self.assertIn('addon registered=0 calls=0', out, call)
        out = self.run_mod('assert(' + base % 'details={start="host"}' + ')', event='error("owner failed")', steps=('close', 'pump=40', 'addon=start', 'pump=40'))
        self.assertIn('addon start 1', out); self.assertNotIn('ran ', out)   # a faulted owner gets no Start press
    def test_addon_handlers_submit_the_mapped_actions(self):
        both = 'assert(host.online.register_addon{version=1,create="host",join="join",leave="host"})'
        out = self.run_mod(both, steps=('close', 'addon=create', 'pump=60'))
        self.assertIn('addon create 2 code=[]', out); self.assertIn('text=ran host', out); self.assertNotIn(' with ', out)
        out = self.run_mod(both, steps=('close', 'addon=join:27015', 'pump=60'))   # the typed passcode reaches the action as the event's text
        self.assertIn('addon join 2', out); self.assertIn('text=ran join with 27015', out)
        out = self.run_mod(both, steps=('close', 'addon=join', 'pump=60'))   # an empty passcode: the action gets no text field
        self.assertIn('addon join 2', out); self.assertIn('text=ran join', out); self.assertNotIn(' with ', out)
        longest = '7' * 64
        out = self.run_mod(both, steps=('close', 'addon=join:' + longest, 'pump=60'))   # the cap is 64 characters; the intent carries all of them
        self.assertIn('addon join 2', out); self.assertIn('text=ran join with ' + longest, out)
        out = self.run_mod(both, steps=('close', 'addon=join:' + longest + '7', 'pump=60'))   # one more cannot be carried: the handler answers 0 and nothing runs
        self.assertIn('addon join 0', out); self.assertNotIn('ran join', out)
        out = self.run_mod(both, steps=('close', 'addon=friends', 'pump=40'))   # no action mapped to the card: 0, nothing runs
        self.assertIn('addon friends 0', out); self.assertNotIn('ran ', out)
        out = self.run_mod(both, steps=('close', 'addon=leave', 'pump=60'))   # leave runs the mapped leave action
        self.assertIn('addon leave', out); self.assertIn('text=ran host', out)
        out = self.run_mod('assert(' + REGISTER + ')', steps=('close', 'addon=leave', 'pump=40'))   # no leave action mapped: nothing runs
        self.assertIn('addon leave', out); self.assertNotIn('ran ', out)
        out = self.run_mod('assert(' + REGISTER + ')', event='error("owner failed")', steps=('close', 'pump=40', 'addon=create', 'addon=join:1', 'pump=40'))
        self.assertIn('addon create 0', out); self.assertIn('addon join 0', out); self.assertNotIn('ran ', out)   # a faulted owner gets no actions
    def test_second_registration_is_refused_cleanly(self):
        out = self.run_mod('assert(' + REGISTER + ')', second='local ok,why=' + ADDON + ';assert(not ok and why=="full")')
        self.assertIn('addon registered=1 calls=1 name=alpha ', out); self.assertNotIn(' error ', out)   # another mod's call is refused: no second add-on
        out = self.run_mod('assert(' + REGISTER + ');local ok,why=' + ADDON + ';assert(not ok and why=="full")')
        self.assertIn('addon registered=1 calls=1 name=alpha ', out); self.assertNotIn(' error ', out)   # the same mod twice: the first copy stays
        out = self.run_mod('local ok,why=' + ADDON + ';assert(not ok and why=="refused")', taken=True)   # another add-on registered first
        self.assertIn('addon registered=0 calls=0', out); self.assertIn('alpha online add-on refused', out)
        self.assertNotIn(' error ', out)   # the add-on's part is taken back
        out = self.run_mod('assert(' + ADDON + ')', event='local ok,why=' + ADDON + ';assert(not ok and why=="unavailable")')   # after init
        self.assertNotIn(' error ', out)
    def test_addon_report_answers_from_runtime_code(self):
        both = 'assert(' + ADDON + ')'
        out = self.run_mod(both, steps=('wait=begin', 'areport=1')); self.assertIn('areport 1 result=1', out)
        out = self.run_mod(both, steps=('wait=begin', 'areport=2')); self.assertIn('areport 1 result=2', out)
        for bad in ('0', '3', '7'):
            out = self.run_mod(both, steps=('wait=begin', 'areport=' + bad)); self.assertIn('areport 0 result=0', out, bad)   # rejected: nothing changes
        out = self.run_mod('', steps=('wait=begin', 'areport=1')); self.assertIn('areport 0 result=0', out)   # without a registration nothing can be answered
        out = self.run_mod(both, steps=('wait=begin', 'areport=2:It did not work.')); self.assertIn('areport 1 result=2', out)   # a failure may carry its text
        for bad in ('areport=1:text', 'areport=2:bad\x01text', 'areport=2:'):
            out = self.run_mod(both, steps=('wait=begin', bad)); self.assertIn('areport 0 result=0', out, bad)   # text only with a failure, and it must be valid
        out = self.run_mod(both, steps=('cancel', 'wait=begin', 'areport=1')); self.assertIn('areport', out)
        # One answer per wait, and only while it is open: no wait, a closed wait and a second answer are all refused.
        out = self.run_mod(both, steps=('areport=1',)); self.assertIn('areport 0 result=0', out)
        out = self.run_mod(both, steps=('wait=begin', 'wait=end', 'areport=1')); self.assertIn('areport 0 result=0', out)
        out = self.run_mod(both, steps=('wait=begin', 'areport=2', 'areport=1')); self.assertIn('areport 1 result=2', out); self.assertIn('areport 0 result=2', out)
    def test_native_addon_report_in_host_h(self):
        # online_addon_report(ok, text) with host.h's own values (0 failed, 1 ok): the same answers as mod_native_ui_addon_report.
        both = 'assert(' + ADDON + ')'
        out = self.run_mod(both, steps=('wait=begin', 'oreport=1')); self.assertIn('oreport 1 result=1', out)
        out = self.run_mod(both, steps=('wait=begin', 'oreport=0')); self.assertIn('oreport 1 result=2', out)
        out = self.run_mod(both, steps=('wait=begin', 'oreport=0:It did not work.')); self.assertIn('oreport 1 result=2', out)
        for bad in ('oreport=1:text', 'oreport=0:bad\x01text', 'oreport=0:'):
            out = self.run_mod(both, steps=('wait=begin', bad)); self.assertIn('oreport 0 result=0', out, bad)
        out = self.run_mod('', steps=('wait=begin', 'oreport=1')); self.assertIn('oreport 0 result=0', out)   # no add-on registered
        out = self.run_mod(both, steps=('oreport=1',)); self.assertIn('oreport 0 result=0', out)   # no wait open
    def test_native_report_needs_the_wait_number(self):
        # online_addon_report(wait, ok, text): the number is online_addon_wait(). 0 and the number of an earlier wait are refused.
        both = 'assert(' + ADDON + ')'
        out = self.run_mod(both, steps=('wait=begin', 'oreport0=1')); self.assertIn('oreport0 0 result=0', out)
        out = self.run_mod(both, steps=('wait=begin', 'areport0=1')); self.assertIn('areport0 0 result=0', out)
        out = self.run_mod(both, steps=('wait=begin', 'wait=begin', 'oreportold=1')); self.assertIn('oreportold 0 result=0', out)
        out = self.run_mod(both, steps=('wait=begin', 'wait=begin', 'oreportold=0', 'oreport=1')); self.assertIn('oreportold 0 result=0', out); self.assertIn('oreport 1 result=1', out)
    def test_addon_toast_from_runtime_code(self):
        out = self.run_mod('assert(' + ADDON + ')', steps=('atoast=From native code',)); self.assertIn('atoast 1', out)
        out = self.run_mod('assert(' + ADDON + ')', steps=('atoast=',)); self.assertIn('atoast 0', out)
        out = self.run_mod('', steps=('atoast=From native code',)); self.assertIn('atoast 0', out)   # no add-on registered: nothing is shown
    def test_cancellation_withdraws(self):
        out = self.run_mod('assert(' + REGISTER + ')', steps=('cancel', 'native=2'))
        self.assertNotIn('ran ', out)

if __name__ == '__main__': unittest.main()
