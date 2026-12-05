# Test hooks

The test hooks let a run drive the game with no controller and no person at the keyboard: a virtual gamepad, a test
plan that opens the menu, presses buttons and takes pictures, and a settings file of the test's own. They are for
checking a change in the real game, unattended, on your own machine (they need the game files and a GPU, so they do
not run in CI).

They are built into every build and cost nothing while no test key is set (see [Cost when off](#cost-when-off)).

## Turning them on

Every key in a `runtime/cfg_rows/test_*.inc` file is a test key. Setting any of them in the environment (or with
`--set`, which sets it there) to anything but empty or `0` turns the test hooks on for that run. Test keys are read
from the environment only, never from `xcx.ini`: the fake pad takes over the controls and the menu, so a line in a
player's `xcx.ini` must not be able to turn it on. The one value read through the settings is `XCX_TEST_GPU_NAME`,
once the hooks are on, so a plan's `set` line can change it. The log says when the hooks are on:

```
test hooks: on (XCX_FAKE_PAD XCX_MENU_TEST_CAL)
```

| Key | What it does |
|---|---|
| `XCX_INI=<file>` | Read and write that file instead of `xcx.ini` next to `xcx.exe`, so a test that changes settings leaves the player's file alone. Without it, a run with the test hooks on writes no settings file at all: whatever changes a setting (a plan line, a menu row, F11's window size), the change holds for that run only, and the log says so once. |
| `XCX_FAKE_PAD=1` | An SDL virtual gamepad stands in for a controller. Real controllers are ignored, and so are the keyboard and the mouse, by the game's controls and by the menu (F1, Esc, F10 and F2 do nothing), so a person at the machine does not steer the run. F11 still switches the window mode, and typing still reaches the game's own text entry. Its sticks rest until the plan moves them. |
| `XCX_FAKE_PAD=<file>` | The same, with stick positions from a file: lines `<frame> <lx> <ly> <rx> <ry>` (raw SDL axes, -32768..32767, y down), each from that presented frame on, in any order. |
| `XCX_MENU_TEST_CAL=<file>` | A test plan (below). |
| `XCX_MENU_TEST_CAL_AT=<frame>` | The presented frame the plan starts at (default 600). |
| `XCX_MENU_TEST_DIR=<folder>` | Where the plan's pictures go (default: the current folder). A diagnostics key, not a test key: it does not turn the hooks on by itself. |
| `XCX_MENU_GEOM=1` | Log each menu row's value column as drawn (`menu: row geom <key>: ...`); the plan's `click` needs it. |
| `XCX_TEST_GPU_NAME=<text>` | The first graphics card shows under this name, to see a long value in the menu. Read through the settings once the hooks are on, so a plan's `set` line can change it during the run. |
| `XCX_HIDE_UI=1` | Skip the game's UI draws (HUD, minimap, prompts) and the plan's box, for clean pictures. |
| `XCX_TIME_OF_DAY=HH:MM` | Set the game's clock (forward only: an earlier time is the next day's, as the game's own Change Time does). It is set once the clock can be used (the save loaded, the clock running and read as one: the same check as the Game tab's Day length), and only while the game's clock update runs (not on the title screen or during a load). `XCX_TIME_OF_DAY_AT=<s>` picks the moment on the run's clock, which starts at the first presented frame, the title screen included (default 2: as soon as the clock can be used), `XCX_TIME_OF_DAY_THEN=HH:MM@<s>,...` adds up to 8 jumps on the same clock (any order: the one due earliest is set first), `XCX_TIME_OF_DAY_LOG=<s>` logs the clock every that many seconds (from 0.5). Each set is logged once it holds (`tod: set 06:10 -> 18:30: clock reads 18:30`); one the game undoes is written again for up to 10 s, then logged `MISSED`. A save made afterwards keeps the new time: run on a copy of the profile. Game build 2.0.0 only; a clock the Game tab's Day length gives up on drops the sets still asked for (logged). |
| `XCX_WEATHER=<row>\|clear\|game` | Every weather roll the game makes applies that row (1..64) of the continent's weather table instead (`clear`: row 1, clear in Primordia; `game`: the game's own). Each row the table accepts is logged (`weather: applied row 1 (the game asked for row 4)`; the same row again within 5 s is counted). A roll the game's table checks skip (no table yet, or a row outside it, such as a pinned row the continent's table lacks) is never accepted: every 5 s the log says how many rolls were asked for and how many accepted, when fewer were accepted. One path in the game applies weather without the rolls (not traced): it is neither pinned nor logged. Game build 2.0.0 only (another build logs that it has no weather patch). |
| `XCX_CAM_LOG=<presents>`, `XCX_CAM_PROBE=1` | Log the camera (position, look, yaw, pitch, field of view) every that many presents (1 to 1000000); or capture it without the log. A plan with a `cam`, `warp`, `jump`, `turn`, `spot` or `spotsave` line turns the capture on itself. |
| `XCX_SPOT_DIR=<folder>` | Where test spots are kept (up to 511 characters; default `<profile>/test-spots`, so give a test that copies its profile a folder of its own): `spots.jsonl`, one line per spot, and a picture each. |
| `XCX_START_JUMP=<id>` | The game's own fast travel to that jump (skip travel) id (1 to 65535), 8 s after the field is first ready (below), with no plan: for framing a view by hand. Like any test key, it turns the test hooks on by itself. |
| `XCX_NAV_TRACE=1` | Log the Mods tab's focus around each pad or arrow press (see [Debug traces](#debug-traces)). |
| `XCX_ROMFS_TRACE=1`, `XCX_ROMFS_TRACE_STACK=<text>` | Write every distinct path the game looks up to `romfs-trace.txt` (see [Debug traces](#debug-traces)); with the second, the guest call chain for paths containing that text. |
| `XCX_RENDER_LIST_WATCH=1` | The slot flip does not wait for the render job; the flips that meet a running job, and lists that close in another slot than they opened in, are logged ([architecture.md](architecture.md), "Threads and cores"). |
| `XCX_RENDER_LIST_DELAY_MS=<ms>` | Once the render thread has flipped, the first five closes of a command list on another thread wait this long (at most 1500). With `XCX_RENDER_LIST_WATCH=1` it brings out the start-up crash the flip's wait prevents. |

The menu's older test switches (`XCX_MENU_TEST`, `XCX_MENU_TEST_SET`, `XCX_BUG_REPORT_TEST`, `XCX_SWKBD_TEST`) and the
input script (`XCX_INPUT_SCRIPT`, [controls.md](controls.md#scripted-input)) work as before and do not turn the test
hooks on. With `XCX_FAKE_PAD`, an input script's stick lines move the virtual gamepad's raw sticks, so they pass
through the stick deadzone and calibration like a controller's. `tools/input/load_save_fast.txt` gets from the title
into the first save as fast as the title allows (a press `every` few ticks `until world`).

`XCX_HIDE_UI` (and a plan's `hideui on`) skips the draws into the presented window image, the game's interface, except
the frame's first one when it brings the 3D scene in: the game's FXAA and scaling, or at `render_scale` 100 a
full-screen copy. Both are recognized by their programs (game version 2.0.0). On another version the hidden picture is
black, unless DLSS writes the window image (DLSS on, `render_scale` not 100, no supersampling).

## Test plans

A plan is a text file, one action per line. A `#` at the start of a line, or one with a blank on each side, starts a
comment; a `#` inside a name (`##reset`, `KEY#cell`) is part of it. It runs in one boot: from its start frame, each
line runs once the one before it is done. After the last line the test's `XCX_INI` is written (without `XCX_INI`, no
settings file is) and the game quits, unless the plan says `stay`. Each step shows in a box at the top left (title, step number, what it checks,
and the live values of the `show` keys), and the log says what each line did, so a test reads its result from the log
and its pictures. A plan needs no `step` line; without one nothing is shown.

```
title Stick calibration
show STICK_CENTER_L STICK_CENTER_R
step drift Calibrate with the left stick resting off center
pad 1200 -800 0 0
cal
probe after
shot result
```

| Line | Does |
|---|---|
| `step <name> <what>` | A new step: logged as `menu: test step <i>/<n> <name>: <what>`, shown in the box. Opens the menu on Controls unless the plan has `nomenu`. |
| `count <first> <total>`, `title <text>`, `show <KEY>...`, `boxscale <percent>`, `runpct <n>` | How the box numbers and titles the steps, which settings it lists (up to 8), its size (50 to 300 %), and how far a longer run is (0 to 100). |
| `nomenu`, `stay` | Steps leave the menu as it is; the game keeps running after the last line. |
| `set <KEY>=<value>` | Change a setting as the menu would (`XCX_` optional); `-` resets it. A key the environment sets keeps the environment's value. |
| `pad <lx> <ly> <rx> <ry>`, `wobble <axis> <amp>`, `unplug`, `plug` | The fake pad's sticks, an axis (0 to 3) that jitters every 3 frames, the pad unplugged and back (the plan goes on once the pad reads again). |
| `button <NAME>[+<NAME2>] [frames]` | Switch button(s) held on the fake pad for that many frames (default 6): A, B, X, Y, L, R, ZL, ZR, PLUS, MINUS, LEFT, UP, RIGHT, DOWN, LCLICK, RCLICK. |
| `padpress <label>[ @n]` | Press the menu button shown as `<label>` (the n-th from the top when several are) the way a player would: the fake pad's D-pad steers the cursor there, then A. It finds the buttons ImGui draws with that label, such as Continue and Quit game; the settings rows draw their own text, so `focus` reaches those. The cursor has to be able to get there with the D-pad: from the Controls tab's binding table it can't, so open another tab first. |
| `click <XCX_KEY> left\|right` | A mouse click on that row's arrow (needs `XCX_MENU_GEOM=1`). |
| `tab <name>\|off`, `focus <XCX_KEY>`, `close` | Open the menu on a tab (display, graphics, game, sound, controls, advanced, mods, cheats; another name is logged and opens Controls), put the cursor on a row, close the menu. |
| `cal [nowait]`, `calwait`, `clear` | The Controls tab's Calibrate and Clear buttons; each calibration also saves `menu-cal-<step>-<name>-<n>.png`. |
| `world <seconds>`, `scriptdone <seconds>`, `wait <frames>` | Wait until that long after the game starts loading a save (the title first), until that long after the input script's last press, or a number of frames. |
| `probe <label>` | Log the pad's raw and shaped sticks. |
| `shot <label>` | This frame as `menu-shot-<step>-<name>-<label>.png` in `XCX_MENU_TEST_DIR` (characters a file name can't hold become `_`). |
| `hideui on\|off` | As `XCX_HIDE_UI`, from this point (the plan waits 3 frames for it to reach the picture). |
| `cam <label>`, `pos <label>` | Log the camera, or the party leader's position, zone and facing. |
| `warp [<zone>:]<x>,<y>,<z> [@<degrees>]`, `warp +<dx>,<dy>,<dz> [@<degrees>]` | Move the party there with `runtime/dev_warp.c` (within 250 units at once, farther by the game's map jump with its load), facing as the leader faces now or the way given (0 is +z, 90 is +x). The plan waits until the leader stands within 2 units of x,z and the new place is drawn (up to 60 s), logging `arrived` or `NOT moved`, then half a second (a map jump: 1.5 s, its fade-in). A zone is needed only for a target in zones 6000 and 7000; each coordinate is at most 100000. A target the leader already stands on is no move, and its `@` facing is not applied. |
| `jump <id>` | The game's own fast travel to a jump (skip travel) id, 1 to 65535 (fade, load, the party placed as the game does it); the plan goes on at once. The id is not checked against the game's table: 60000, past its end, put the party below the ground at (0, 0, 0) of Sylvalum. |
| `spotsave <name> [note]`, `spot <name>` | Save the place and view as they are now, with a picture (`<name>`: letters, digits, `-` and `_`, up to 48, not a Windows device name such as `CON`; matched without regard to case; default `spot-<date>-<time>`; saved again, the last line wins); go back to a saved one (warp, 2.5 s for the world to stream in, zoom, then the camera turned to its yaw and pitch with the fake pad's right stick). |
| `turn <degrees>\|@<yaw> [pitch]`, `turn relearn` | Turn the camera by an angle or to a yaw (pitch -90 to 90) with the fake pad's right stick; learn its stick directions again. `turn` and `spot` need `XCX_FAKE_PAD`. |
| `time HH:MM` | Move the clock there (forward only, as `XCX_TIME_OF_DAY`). The plan goes on once the set holds and the light has followed (1.5 s after the write), or once it was logged `MISSED`, so a picture after it shows the new light; after 120 s without a usable clock the line is withdrawn (logged) and never applied later. |
| `weather <row>\|clear\|game` | The next weather change applies that row (needs `XCX_WEATHER` set, which arms the weather patch). |
| `fnrec <label> start\|stop` | Count every lifted game function the game runs between the two lines, written at `stop` to `fnrec-<label>.txt` (see [Debug traces](#debug-traces)). |
| `watch <hex address>\|alias+<hex offset>\|main+<hex offset>` | Arm the `XCX_WATCH` write watchpoint on an address found while running (Windows; see [Debug traces](#debug-traces)). |

The party lines (`pos`, `warp`, `jump`, `spot`) work on the 2.0.0 game only, and the moves not together with
`XCX_DEV_WARP`, whose warp after every load would undo theirs. `warp`, `jump` and `spot` first wait, up to 60 s, until the field is ready:
the world loaded, the party leader there for a second, the camera (when captured) drawn near them, and a `jump` asked
for before has landed; the game drops a move asked for during a load. Moves and jumps discover landmarks as the
game's own travel does (experience, achievements), so run them on a test profile.

Other parts of the runtime add their own lines (`test_plan_op` in `runtime/test_hooks.h`); a line nobody knows is
logged as not understood and skipped. A plan holds up to 1024 lines of up to 510 characters (line end not counted) (159 after the line's
name); a longer line, or the lines past the 1024th, are logged and left out. A line that waits gives up with a log
line and goes on: a calibration or a settings write after 120 s, a pad plugged back in after 120 s, the save's load
and the input script after 900 s.

## Running a test

`tools/run_game.py` runs a plan on a copy of a profile (never the real one), with the virtual gamepad, a settings
file of the run's own and a run folder for the log and the pictures, then checks the log. The same command works on
Windows and Linux:

```
python tools/run_game.py build/upd --plan tools/input/plans/stick_probe.txt --fast-title --expect "probe rest: pad 1 raw 0,0,0,0 shaped 0,0,0,0" --reject "plan line not understood"
```

| Option | Does |
|---|---|
| `--plan <file>` | The plan. The run ends after its last line, so `--seconds` is not needed; with `--seconds` as well, the run also ends at that game time. |
| `--tag <name>` | Names the run folder and the profile copy (`<build>/prof-<tag>`, deleted after the run). Default: the plan's file name without `.txt`. Letters, digits, `.`, `_` and `-`, starting and ending with a letter or digit. A second run with the same tag on the same build, or the same run folder, is refused while the first runs. The runner keeps that lock in one small `run-<hash>.lock` file in `build/run-slots` per tag and run folder used; the files are harmless and can be deleted when no run is going. |
| `--out <dir>` | The run folder (default `build/test-runs/<tag>`): `xcx.log`, `plan.txt`, `xcx.ini`, `input.txt` (the input script), the pictures. Emptied first; a folder that is not empty and was not made by `run_game.py` is refused. `--log <file>` puts the log elsewhere. |
| `--fast-title`, `--script <file>` | The input script that gets from the title into the save: `tools/input/load_save_fast.txt` (as fast as the title allows), or another one. Default `tools/input/load_save.txt` (fixed times). |
| `--save <backup>`, `--profile <dir>` | A folder of `build/save-backup` to swap into the profile copy, and the profile to copy (default `build/profile`). |
| `--ini <file>` | The run's settings (default: a copy of the build's `xcx.ini`, or an empty one). The run writes only its copy. Test keys in it do nothing: they come from the environment (`--env`). |
| `--expect <regex>`, `--reject <regex>` | Log lines that must, or must not, appear (repeatable). Each prints ok or FAIL with the line it matched. |
| `--env KEY=VALUE` | More settings for the run, in its environment (repeatable): the way to give it test keys. |
| `--timeout <s>` | Stop a run that never ends: default 1200 s with `--plan` (longer than one of the plan's own 900 s waits, so the game's line saying what it waited for usually comes first), none without. |
| `--real-pad` | No virtual gamepad: the controllers, keyboard and mouse reach the run. |
| `--mods` | Load the build's mod packages (`<build>/mods`, `XCX_MOD_DIR`). Without it the run gets an empty mod package folder, so the result does not depend on which packages are installed. Game-file mods already in the build's romfs index still apply. A run with `--seconds` or `--shot` loads no mod packages either way. |
| `--show` | On Windows, open the window on top; by default it opens behind the other windows. On Linux it always opens in front. |

The exit code is 124 when `--timeout` stopped the run, else the game's own when it is not 0 (on Linux, a game ended
by signal n gives 128 + n, as in the shell), else 1 when a check failed, else 0. `--ini`, `--out`, `--real-pad` and
`--mods` work only with `--plan`; without it the runner starts a `--seconds` run as before (no input but the script).

To run without the runner (under a debugger, say), set what it sets: `XCX_MENU_TEST_CAL` (the plan),
`XCX_MENU_TEST_DIR` (the run folder), `XCX_INI` (the run's settings), `XCX_FAKE_PAD=1`, `XCX_INPUT_SCRIPT`,
`XCX_ASSUME_FOCUS=1`, `XCX_BACKGROUND_WINDOW=1` and `XCX_MOD_DIR` (an empty folder), with `XCX_INPUT` unset, then start
`xcx.exe --profile <a profile copy>` (`./xcx` on Linux) in the build folder.

`tools/input/plans/` has two to start from, each with its command line at the top: `menu_tour.txt` (each tab of the
menu pictured, all but Cheats, which shows only with cheats on) and `stick_probe.txt` (the virtual gamepad's sticks
through the deadzone).

## Debug traces

For finding out what the game does, rather than checking a result: which files it reads, which of its functions run,
who writes a value, where the menu's focus goes. They write a lot or slow the game down, so a run turns on only the one
it needs.

**Files the game reads.** `XCX_ROMFS_TRACE=1` writes `romfs-trace.txt` to `XCX_MENU_TEST_DIR` (default: the current
folder): each distinct path the game looks up in its archive, once, with the milliseconds since the first one, as the
archive keys it (lower case, `/` between folders). Lookups, whole-file reads and streamed reads all pass the same place
(`runtime/romfs_mods.c` `romfs_mod_declines`), so the list holds what the game asks for whether or not a mod has the
file: the files a mod would replace to change a place, a menu or a fight. Paths that are not plain ASCII are not
keyed, so not listed. Up to 65536 paths; past that the log says so and the rest are left out. Each line is written to
the file as it comes, so a run that crashes keeps the paths up to the crash. With `XCX_ROMFS_TRACE_STACK=<text>` (up
to 127 characters, matched in lower case with `/`), every path containing that text is followed by the guest call
chain that looked it up (the return address and up to 16 frames, as `main+0x...`), to find the game code that loads a
file. Without `XCX_ROMFS_TRACE`, `XCX_ROMFS_TRACE_STACK` only turns the test hooks on (the log says no trace).

```
       0 monolib/system_font.txt
    4636 map/mapcoli/ma01a_grd.wihkar
         lr main+0x13b8ed4
         frame  0 main+0x13b8ed4
```

**Functions the game runs.** A plan's `fnrec <label> start` and `fnrec <label> stop` count every lifted game function
entered between them, on every guest thread, and write `fnrec-<label>.txt` to `XCX_MENU_TEST_DIR` at `stop`: one line
per function, in the order they were first called, with its address as `<module>+0x...` (`main`, `subsdk0` or `sdk`),
the number of calls, the first caller (`lr`), the first `x0` and its place in that order (`seq`). Two windows compared,
one idle and one around an action (a button, a menu, a warp), show the functions the action ran. One window at a time;
a label is letters, digits, `-` and `_` (up to 48). A window with no `stop` stays on until the run ends.

```
fnrec idle start
wait 60
fnrec idle stop
button A
fnrec press start
wait 60
fnrec press stop
```

(`button` needs `XCX_FAKE_PAD`, which `tools/run_game.py` sets.) While a window is on, every function entry costs a
hash and an atomic add, which slows the game a lot: keep windows to a second or two. The first `start` allocates 36 MiB
(a table of 1048576 slots and the list of the slots in use), kept for the rest of the run; a function that finds no
free slot near its hash is counted, and the log line at `stop` says how many calls that was. `stop` writes the file on
the frame that presents (a few thousand lines: a hitch of some tens of milliseconds, after the window). It uses the
hook every lifted function has: `FN_ENTER` (`runtime/cpu.h`) calls `fnprof_hit` while the global `g_fnprof` is set,
and only a `fnrec` window sets it, so fnrec adds nothing to the lifted code (see [Cost when off](#cost-when-off)).

**Who writes a value (Windows).** `XCX_WATCH=<hex address>` (a diagnostics key, read from `xcx.ini` too, which does not
turn the test hooks on) watches 4 bytes: the first 16 writes that reach them are logged with the host instruction, the
lifted function and the guest call chain (`watch: write ...`), and each is let through. A write that starts on them
always counts; one that starts up to 31 bytes before them (a store of up to 32 bytes, as `memset` and `memcpy` make)
counts when it changed them, so such a write of the same value is not logged. `XCX_WATCH=alias+<hex offset>` names an
address in the alias region, whose base is chosen at start-up, by its offset. The 4 bytes must sit in one page. Once
that page is committed and writable (code, read-only data and no-access pages are never armed), it is made read-only;
a write to another variable on it is let through for that one instruction (the trap flag) and the page is read-only
again right after. When the runtime makes the page writable again (a frozen region thawed, a copy-on-write block saved, an alias view
mapped again), the watch puts the protection back within a millisecond. A plan's `watch <hex address>|alias+<hex
offset>|main+<hex offset>` line arms it on an address found while running, `main+` being an offset in the game's own
data, as fnrec and the romfs trace print addresses (one watchpoint per run, from either). On Linux the key and the line
log that the watchpoint is Windows only.

What it does not see, and what it costs: a write by another thread while one thread's write is let through goes
through unlogged, or, when that thread's write started up to 31 bytes before the 4 bytes, is logged as that thread's;
writes in the millisecond before the protection is put back go through unlogged. Until 16 writes are logged, every write
elsewhere on the page costs two exceptions. A file read into the page while it is armed fails (the system's write into
a read-only page is refused, not faulted), so watch the variable, not a buffer the game reads files into. While armed,
the page also reads as not writable to the rest of the runtime: its 2 MiB region is not frozen, its block gets no
copy-on-write copy, and a cheat that writes there finds it read-only. A write after the page was made no-access goes
on to the crash handler, as without the watch.

**The Mods tab's focus.** `XCX_NAV_TRACE=1` logs the menu's focus on the Mods tab at the start and end of each frame,
for 8 frames after arriving at the tab and after each D-pad, A, L/R or arrow key press (`nav start f<frame>
keys[...] nav=<id> win=<window> ... listf=<id>@<frame> want=<id>`): ImGui's focused item, window, layer and
rectangle, the move it is making, and the page's own list focus. For focus bugs a picture does not show, such as the
cursor skipping a row or a press that moves nothing.

## Cost when off

The hooks are compiled into every build. With no test key set they cost one predicted-not-taken branch at each place
they hook into a hot path, the same pattern as the function profiler's `FN_ENTER`. The weather pin's patch set
(`recomp/patches-upd.txt`, `weather`) is off unless `XCX_WEATHER` turns it on (or the set's own switch,
`XCX_WEATHER_PATCH`, an ordinary patch set switch and not a test key: with no row pinned the game's own row applies,
and the sites only store to the patch page); off, it is the patch sets' usual switch test at its two sites, in the
function that applies a weather change (a few times per area, not per frame):

| Where | How often | The check |
|---|---|---|
| `vk_exec_draw.c`, the draw setup | every draw | `TEST_HOOKS_ON()` before the hide-UI test, and again before the world probe's camera capture |
| `nvn_api_obj.c`, `nvnQueuePresentTexture` | every present | before noting the presented image |
| `boot.c`, `rt_frame_presented` | every frame | one call for all of the hooks' per-frame work, and a hook's picture handed to the shot writer |
| `input.c`, the gamepad read | every input poll | before the fake pad's update |
| `ui/menu.cpp`, the overlay frame | every frame | before the test plan |
| `ui/menu.cpp`, `ui/option_rows.cpp` | while the menu is open | before the plan's and the row log's work |
| `boot.c`, start-up | once | before the time and weather pins, the world probe and the debug traces start |
| `romfs_mods.c`, `romfs_mod_declines` | every file the game looks up | before the romfs trace |
| `ui/mods_page.cpp`, the Mods tab | twice per frame while the tab is open | before the focus trace |
| ImGui's item code (`IMGUI_ENABLE_TEST_ENGINE`) | each menu item, while the overlay is drawn | ImGui's own `TestEngineHookItems` flag, which only a plan with `padpress` lines sets |

The function recorder (`fnrec`) adds no site: `FN_ENTER`, at the entry of every lifted function, tests `g_fnprof`
(predicted not taken) and calls `fnprof_hit` when it is set. The recorder lives behind that call (`fnprof_hit` in
`runtime/main.c` hands it to `runtime/test_traces.c`), so the generated code does not depend on it, and only a plan's
`fnrec` window sets `g_fnprof`. The write watchpoint costs nothing unless `XCX_WATCH` or a `watch` line arms it: until then no
exception handler or thread exists.

`TEST_HOOKS_ON()` tests a global set once at start-up (`runtime/test_hooks.c`). `tests/test_hooks_gate_test.py` (run
by the content guard workflow) fails when hook code is reached without it, so a later hook cannot add a cost
unnoticed; ImGui's checks are its own and sit outside that test (they run only while the F1 menu or another overlay is
drawn). Our switch does not gate them (nor the weather pin's patch sites, below): ImGui's item hooks are a compile-time
choice, and `padpress` needs them in the same build players run, so the default build keeps them. Their cost is
ImGui's flag test per item while the menu or an overlay is drawn. The item hooks ImGui calls are
implemented in `runtime/ui/menu.cpp`; ImGui's separate test engine is not used.
`tools/build_game.py --no-test-hooks` makes the test the constant 0, so the compiler drops every `TEST_HOOKS_ON()`
site, builds ImGui without its hooks and leaves `XCX_INI` unread; the hook functions themselves are still compiled,
with nothing calling them but `fnprof_hit`, whose call into the function recorder is reached only once a `fnrec` line
sets `g_fnprof`, which such a build never registers. `XCX_WATCH` is not a test hook and works in every build. A run with a test key set then logs that the build has no test hooks. The weather pin's
patch set is not one of those sites: the generator writes it into every build, this one included, as its usual
switch test, and `XCX_WEATHER_PATCH` can still turn it on there (the game's own row then applies, since nothing pins
one).
