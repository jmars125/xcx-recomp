# Game state in the log

`runtime/state_log.c` writes where the player is in the game, and what changes while they play, into `logs/xcx.log`.
A bug report's log (or a crash report alone) then says enough to rebuild that point: which chapter and step, which
missions are taken or done, the party, levels, funds, where the party stood and the time of day. It writes ids and
numbers only: no names, no game text, nothing from the player's system.

On by default. `state_log = 0` in `xcx.ini` (`[diagnostics]`) or `XCX_STATE_LOG=0` turns it off; it has no menu row.
It runs on the 2.0.0 game only (its addresses are 2.0.0's) and logs one line saying so on other versions.

## Lines

A thread compares the game's flag store (the store `runtime/dev_state.c` describes; its addresses are in
`runtime/flag_store.h`) every 250 ms. A full snapshot (a `state:` line and its `state-store:` lines) is the base; the
`state-change:` lines after it carry the state forward, and `state:` lines on their own are for reading by eye.

| Line | When | What |
|---|---|---|
| `state: story 8023, map ma9990, pos -3853 95 6239, time 13:58, Cross Lv 34 class 1 rank 10, party 11,12,14, funds 97220, division 4, accepted 16, flight 0 (load, t=5.8)` | with each full snapshot, at every save commit, and every 5 minutes when a value that is not muted changed | a summary to read by eye; party members by pc id; `t` = seconds since start; the reason in parentheses: `load`, `save`, `bug report`, `changes`, `timer` |
| `state-store: v1 <n> <crc> <k>/<parts> <base62> (load, t=5.8)` | the full snapshot, right after its `state:` line | the store and a few game data fields, below |
| `state-change: t=27.8 2:3957 0>3 1:6437 0>1 t=31.2 2:3958 0>1` | play changes store values | `<bits>:<index> <old>><new>` per value, after the `t=` of the look that saw it, up to 48 per look. The changes of up to 10 s go into one line, written before any `state:` line |

A full snapshot is written:
- once a save has loaded: a second with no change as large as a load and the game clock running, or 15 s after the
  load began, whatever the store and the clock do (the clock stands at Day length 0 and while a menu is open). A look
  in play that changes as much as a load (64 words or more) is taken for one too and written as `load`;
- when a bug report is made, also while a load is waited on;
- after a look with more than 48 changes (`changes`; a line before it says how many were left out);
- when 400 changes were logged since the last one (`changes`), so the crash report's copy of them is complete;
- at every 5th save commit (counted from the load);
- every 30 minutes when a value that is not muted changed (`timer`).

A value that changes more than 6 times a minute (a timer) is muted, with one line saying so. Its current value is
written as a change before each summary and once it has been still for a minute, when the mute ends; a full
snapshot carries it in the store. A muted value ticking doesn't count as a change, so an idle or paused game adds no
lines.

The bug report waits up to 2 s for its own full snapshot before it packs the log, and not at all when the setting is
off or no save is loaded.

So every log, and with it every bug report, carries the player's progress as ids and numbers: no names, no text, no
paths. The bug report's "Add the save to the bug report" switch adds the save files themselves on top of that, for
bugs that need the save as the game holds it; its description in the menu says the log carries the progress either
way.

At a crash, the crash report (`crash.txt`) ends with a "Game state (state_log)" block: the last `state:` line, the last
full snapshot's `state-store:` lines and every change logged since it (among them those still waiting for their
line), so the report alone is enough even when other lines filled its log tail. A `state-loading:` line in the block
says a load had begun (the state shown is from before it); a `state-gap:` line says how many changes were lost, which
happens only when full snapshots keep failing (a failed one is tried again after a second, then after twice the wait
each time, up to 10 minutes).

### Size

A full snapshot of a played save is about 2.5 KB of lines (a ~180-byte summary and two store lines). A save commit or
a 5-minute summary adds about 180 bytes, a change about 12 bytes. From those sizes, an hour of play with a few saves
and a few hundred changes comes to about 15 to 30 KB; an idle hour adds nothing.

## The state-store payload

`v1` is the line's layout. The base62 text (`0-9A-Za-z`) of the `<parts>` lines joined in order holds, in groups of 6
digits (most significant first), little-endian u32 words of a raw deflate stream of `<n>` bytes (the last word padded
with zeros) whose CRC-32 is `<crc>`. A reader skips a snapshot whose CRC does not match (a cut or edited line).
Letters and digits only because the bug report masks personal data in its copy of the log (`runtime/pii_mask.c`):
it rewrites paths (base64's `/` looks like one) and whole words that are the player's names, and a line of base62 is a
single word that can't be one. Inflated, little endian:

- `"XSL1"` (the payload's version), u32 store size, the flag store (1, 2, 4, 8, 16 and 32-bit arrays at +0x0,
  +0x2000, +0x2800, +0x3800, +0x5800, +0x6800);
- records until the end: u32 game data offset, u32 length, the bytes. The fields: per character (23 entries of 0x7F8
  bytes from +0xF8) level and EXP (+0x7A: u16, u32), class and rank (+0x2F0), affinity (+0x7B0), roster state
  (+0x7F4); Cross's class table (+0x1B38C); funds, Miranium, tickets and the party list (+0x1B5CC); division
  (+0x79ACC); the stored position (+0x95560); the accepted mission list's count and the list (+0x97668, +0x95728);
- a last record at offset 0xFFFFFFF0: the party leader's live position (3 f32), the time of day in minutes (f32), the
  map id (8 characters).

The game data offsets are those of the 2.0.0 game data object (`main+0x1DC1408`). A played save's payload deflates
to about 1.5 KB.

## Reading it back

`tools/state_log.py` takes an `xcx.log`, a bug report zip or a `crash.txt`, finds the newest complete full snapshot
(all its parts there and the CRC right; a damaged one falls back to the one before), applies the `state-change` lines
after it, and prints the state: story, map, position, time, funds, division, party, each character's level, EXP,
class and rank, the accepted missions and how many missions are taken or done.

- A zip is read for its `logs/xcx.log`. Its `crash.txt` is the newest crash of any run, not necessarily of the run in
  the log, so it is read only with `--at crash` or when the log has no snapshot.
- A `crash.txt` is read for its state block, which is as of the crash.
- `--at t=<seconds>` reads the state as of that time in the run: the flag store to the look, except muted values
  (Limits). Levels, funds, the party and the position come from the snapshot; the `state:` lines give them at each
  save and summary. `--at crash` reads an `xcx.log` as of its `FATAL:` line.
- `--dev-state <file>` writes an `XCX_DEV_STATE` file (`runtime/dev_state.c`): the story's progress, the accepted
  missions and every mission state that is not 0. dev_state takes as many settings as the store has mission states
  plus a full accepted list.
- `--json <file>` writes everything decoded, all the store's values that are not 0 included; `--store <file>` the
  store's 0x7800 bytes.
- A log with only other line or payload versions gets a message naming them.

`tools/savegen/describe.py` reads the same files and writes a recipe for a test save at that point
([save-generator.md](save-generator.md#a-recipe-from-a-save-or-a-log)).

## Cost

On the `state_log` thread, every 250 ms: four memory reads (three pointers and the 30 KiB store) and a compare, about
3 µs. A full snapshot adds about 100 small reads and a deflate of about 40 KB, about 140 µs. Nothing runs on the
game's threads; the save commit only sets a flag.

## Limits

- A `--dev-state` file only writes the values it is given and only adds to the accepted list (it holds no
  `accepted=clear` line): load a save that is no further along than the reporter's (fewer missions taken or done),
  or values the reporter's save has at 0 stay as the loaded save has them. Other flags (the 1, 4, 8, 16 and 32-bit arrays), levels, funds, the party and the position are read
  out, not set back by `--dev-state` (a hand-written `data:` line can set such a field: [testing.md](testing.md#game-state)).
- Between full snapshots the state is the last one plus every change after it. A change line edited by hand goes
  unnoticed until the next full snapshot. A damaged full snapshot falls back to the one before it.
- A muted value is seen at its last written value until the next summary, full snapshot, or minute of stillness.
- A value takes one of 4 slots of the mute table; a fifth busy value on the same slots while all four are muted and
  ticking is logged at every change instead of muted.
- While a load is waited on (up to 15 s), no changes are logged: the load snapshot has them.
- The values a look past 48 changes leaves out are only in the full snapshot that follows it.
- Changes still waiting for their line (up to 10 s) are not in the log a bug report packs when its snapshot did not
  come in time; they are in a crash report's block.
- In the `state:` line a party member can show as a large number (1246733 for member 13): it is the member's
  id with the save's own bytes above it. `tools/state_log.py` gives the id alone.
- `tools/state_log.py` refuses what the game does not write, since a file can come from a stranger: a zip packed in
  another way than stored or deflated (bzip2, LZMA or Zstandard, which some programs can use), a file of over 512 MB in
  a zip, lines about the state that take more than 128 MB of memory, and more than 200,000 changes after a snapshot. A
  snapshot that unpacks to over 1 MB counts as damaged.
- Nothing is written before the first save loads.
