# The in-game main menu: rows, handlers, lists and text

Reference for changing what the in-game main menu (the list that opens with Plus) shows or does from the hooks in
`recomp/*.py` and the runtime code they call. All offsets are `main` offsets in the 2.0.0 build, found with a
disassembler and checked by running the game. The first use is [menu-load-game.md](menu-load-game.md). Hook rules and
widget lookups are in [ui-widgets.md](ui-widgets.md) where that page exists in your branch.

Status: every statement was checked on Linux with scripted input and screenshots unless it says "read from the code".
Nothing was run on Windows.

## The menu object

`rt_*` functions get the menu object as `controller`. Fields used here (offsets from the object):

| Offset | Meaning |
| --- | --- |
| `+0x98` | the menu's layout view (the object passed to the label code) |
| `+0x10b0` | state of the update state machine (1 build, 2 and 3 browse, 4 open a sub-list, 5 and 6 browse it, 7 and 8 choose and wait, 9 and 0xb leave) |
| `+0x10c0`, `+0x10c8` | the row table (pointer) and its row count, 8 |
| `+0x1108` | the selected main row |
| `+0x1160` | the sub-list's visible rows: indices from `+0x1160`, their count at `+0x1188`, the selected one at `+0x1190` |
| `+0x1198` | the entry of the selected row |
| `+0xda8` | which list is active: 0 main, 1 sub-list |
| `+0x1560`, `+0x1564` | a message id a handler sets to say why a row cannot be chosen; the default label id |

## Row tables

Rows are 0x30-byte entries in function-local statics built by `0x836368` on first use. The main table is at
`0x2763140`, eight rows.

| Offset | Meaning |
| --- | --- |
| `+0x00`, `+0x08` | handler: a member function pointer, function and `this` adjustment (the adjustment is stored shifted left by one; bit 0 set means a virtual call) |
| `+0x10` | message id of the row's label (16 bits) |
| `+0x18`, `+0x20` | the child rows: pointer and count; zero for a leaf row |
| `+0x28` | flag byte: 1 for the child rows seen, 0 for rows with children; read when a row is chosen |

The eight main rows, with the number of children:

| Row | Children | Notes |
| --- | --- | --- |
| Party | 9 | 7 shown on a new save; the two Skell rows are hidden until the game's Skell flag (see below) is set; a mod's page ([mod-screens.md](mod-screens.md)) adds one after Soul Voices |
| Missions, Map, Active Members | none | open their screen |
| Intel | 6 | children at `0x2762f00` (span `0x2762d90`), Achievements last; the Feats mod appends a seventh, Feats, and mods' pages ([mod-screens.md](mod-screens.md)) add up to two rows after it |
| Online | 5 | the mod menu appends a row when it is built in and a page is registered, and two for the runtime's own rows: co-op's Return to Squad Leader ([sim-online/world.md](sim-online/world.md) "The range") and Disconnect ([sim-online/addon.md](sim-online/addon.md) "Disconnect") |
| Save | none (see menu-load-game.md: it becomes the Data row with two children) | opens the Save screen |
| System | 6 | has the red new-item dot |

The Online, Intel and Party extras (`runtime/mod_menu_adapter.c`) share one copy of the eight parent rows: each menu build
starts from the game's table, and the copy points each of these rows that has extras at its longer child list. A
synthetic row uses its parent's plain handler and its label id (the page's row in Party's list uses Intel's); the label hook swaps in our text. The Online row's choose
hook catches the mod page's row and Return to Squad Leader before the handler runs, so the menu stays open on the sub-list.
Feats, Disconnect and mods' own pages in Intel's and Party's lists ([mod-screens.md](mod-screens.md)) open something of their own instead: the handler's op 6 opens it, and the menu waits (op 4) until
it has closed, so no button meant for it reaches the list. The runtime's rows, Feats and those pages have a mark in their `this`
adjustment, by which an entry hook on the handler answers for them (`rt_mod_menu_row`, `rt_feats_row`, `rt_mod_screen_row`).

Every sub-list shares one layout and has nine slots. The layout has exactly eight main rows and nine sub rows
(`mc_MenuTitle01..08`, `mc_SubMenuTitle01..09`; probing 09 or higher on the main list finds nothing). A hook alone can't
add a row: the panes are layout data, and no call that creates or moves a pane was found. With a changed copy of the layout it can; "A tenth
sub-list row" below is how the Party list gets one. The
table code builds only two levels: the list builder takes level 0 or 1 and does nothing for another value, so a child
row's own child list is never opened. A third level would mean refilling the sub-list from a hook when a folder-like row is
chosen and handling Back; that was not tried.

## A tenth sub-list row

Once a save has a Skell the game shows all nine Party rows, so the row of a mod's page there
([mod-screens.md](mod-screens.md)) needs a tenth. Two pieces make it (`runtime/party_layout.c` and `runtime/party_row10.c`), for a mod that
wants the row and is on. The layout is made when that is so at the start of the game and stays for the run; a mod turned off later leaves the
row bound and hidden:

**The layout.** `ui/image/03010_mainmenu.wilay` is served with an edited copy, made from the game's own file at its first
load in a run, as for the creator's list ([creator-layout.md](creator-layout.md) has the format). It is kept in `<profile>/party-layout/`
(about 120 KB) and compared with a fresh one each run. An enabled mod's copy of the file wins.

- `mc_SubMenuTitle` gets a tenth child, `mc_SubMenuTitle10`: the 09 row's symbol once more, 0.025 (one row) further down.
  Symbols are numbered in the order the tree is walked, and the display lists and the instance table use those numbers, so
  the new symbol goes in after row 01 and the ones behind it move up by one.
- `mc_FrameSub` is the line with a ring at each row, in four pictures (5, 6, 7 and 9 rings); the labels `lay01` to `lay09`
  show one of them. A new label `lay10`, frames 51 to 55, shows the 5-ring picture and, four rows down, the 6-ring one.

**The row.** The menu's view (menu `+0x98`) keeps its nine sub rows (0xb8 bytes each) at `+0x680`, with the selected row's
number right behind them at `+0xcf8`. The list of shown children (menu `+0x1160`, count at `+0x1188`) holds ten. The tenth
row lives in a small view of ours, as its row 0, bound with the game's own code (`0x66c69c` clear, `0x66a9e0` bind). Entry
hooks then send the game's functions there:

| Function | What it does | For the tenth row |
| --- | --- | --- |
| `0x66ab00`, `0x669c50` | last step of the view's set-up; the view's end | the row is bound, released |
| `0x66ba60` | every row's animation, once a frame | steps ours too |
| `0x66be9c` | plays `lay%02d` for the number of rows | hides the row when there are fewer than ten |
| `0x66bee8`, `0x66bf80`, `0x66c0e8`, `0x66c134` | a row's label, gray, "is it gray", red dot | row 9 becomes row 0 of our view |
| `0x66c27c`, `0x66c380`, `0x66c3d4` | chosen animation, highlight again, "is it running" | on our view while the tenth row is selected |
| `0x66c16c`, `0x66c208` | select a row, select none | split between the two views |

The menu also keeps each child's red dot and gray state in room for nine per main row (12 bytes each from `+0x11ac`, 0x78
per main row), so a tenth child shares the next main row's. Return to Skell, the tenth child here, never has a dot;
`0x83bbc0` and `0x66c134` are answered so. Its gray state is worked out anew each frame and is right.

When the layout has no tenth row (a mod's copy, or the mod was turned on after the start), the mod's row hides itself while the nine game
rows are shown, and the log says so.

## Handlers

A handler is `bool handler(menu, op)`. The list builder and the state machine ask it questions by op:

| Op | Seen as |
| --- | --- |
| 0 | is the row shown at all (false: the row is skipped when the list is built) |
| 1 | can the row be chosen (false: the handler stores a message id at `+0x1560` and the menu shows it) |
| 2, 7 | nothing for the rows seen |
| 3 | returns false for the Save row, true for the plain parent handler's rows except itself; not needed for a new row |
| 4 | has the screen the row opened ended (`!busy` of the scene manager's request) |
| 5 | use the row's own message id (true) or the default id (false) |
| 6 | choose: do what the row does |

Plain parent handlers (`0x838fc0`, `0x838fcc`) answer every op true except 3. Most rows' handlers are jump tables over the
op; a hook on them has to be an entry hook, and `recomp/gen.py` raises if the function takes the all-labels path.

The two hidden Party rows share one condition: both answer op 0 with the same game flag (`0x42e`, read through
`0xc89f0`). They are the Skell gear page (between Fashion Gear and Arts) and a Return to Skell action (after Status).
Forcing the answer true showed them with the greyed look. What sets the flag was not traced.

## Texts

Labels are message ids looked up in message table `0x100`: `table = 0x34bbb0(0x100)`, `text = 0x3de0e4(table, id)`
(a UTF-8 pointer). Scanning ids 0 to 0x3000 this way lists the game's own wording. Findings that matter for the menu:
the game has a "Save", a "Load Game" (the title's and the Load screen's title), and a combined "Save and Load" title, but no
plain "Data" or "Load" (menu-load-game.md says how the two labels are written). `0x917160(widget, {table, id})` sets a label from a table and an id; `0x91720c` sets one from a
raw UTF-8 string (the mod menu uses it).

## The confirm box

The game's question box is opened with `0x929fdc(manager, box)`, the manager being the word at `0x1dc1410`. The box is
0x330 bytes and is copied, so it can be let go of right after. `0x5bc920(box)` makes an empty one.

| Offset | Meaning |
| --- | --- |
| `+0x08` | up to seven choices of 0x68 bytes: two texts of 0x30 bytes, a byte at `+0x60` (0) and a word at `+0x64` (-1) |
| `+0x2e0` | the number of choices |
| `+0x2e8` | the question, a text |
| `+0x328` | a byte: 1 lets B close the box, 0 makes the player choose |

A text is set from a message with `0x9262a0(text, {table, id})` or from UTF-8 with `0x9262cc(text, string)`, which takes a
copy; `0x926214(text)` frees it. `0x5bc9a8(box, table, id, 0, -1)` adds a choice from a message. Ask for the answer each
frame with `0x92a0d4(manager)`: 0 while the box is up, then the choice from 1 on, or -1 for B. Then `0x92a0a4(manager)` ends
it. `runtime/coop_disconnect.c` uses it with text of its own.

## Save and Load requests

The screens for Save and Load are one state. A row asks for it with `0x928620(manager, mode, a, b)`: mode 1 is Save (the
Save row's handler passes `1, 1, 0` through `0x40dc7c`), mode 0 is Load (the title passes `0, 1, 0`). The manager is the
global behind the GOT slot at `0x1d54e40`. While the screen is up the request is busy (`0x9286b8`); afterwards the last
result is the word at `0x271fFa0` (`0x9286e8`): positive for done (it was the position of the chosen slot in the list), -1 for cancelled. The title starts the
loaded game by running the field script `fld_continue` (`0x12ebe4`); the menu can do the same from the field and the
game restarts from the slot.

## Testing a menu change

Run the game on a copy of a test profile, never the real one. `XCX_INPUT_SCRIPT=<file>` replays buttons (lines of
`tick BUTTON frames`, 60 Hz ticks; start-up is slow, so the first presses need generous gaps); `XCX_SHOTS=<from>-<to>:<step>`
with `XCX_SHOTS_DIR` writes screenshots (480x270); `XCX_FPS_LIMIT=60` keeps the ticks steady. With the
test hooks on, the log lists the message id and label of each row of every list the menu shows, and a plan's
`gamemenu` line reaches a row by either ([testing.md](testing.md#the-games-main-menu)). A throwaway entry hook that
logs `x0`, `x1` and `x30` shows which function asks what. Keep such hooks out of the tree.
