# Mod logic: game events and actions

A mod can react to what happens in the game without slowing it down. The game never waits for a mod: it fires an
event, and carries out the actions mods ask for at one safe point a frame.

A Lua mod with `api=2` ([lua-mods.md](lua-mods.md), "Game events and actions (api=2)") hears the events below on the
mod thread, soon after they happen and in the order they happened (later while a save loads), and asks for the
actions below. What a mod may rely on, and what it may not, is in [lua-mods.md](lua-mods.md), "What a mod may rely
on".

Code: `runtime/mod_events.c` (events and the action queue), `runtime/game_watch.c` (fast travel, party wipe, zone moves,
coming into New LA and a defeat's family, noticed while a mod listens), `runtime/game_field.c` (the defeat report and
the field's HUD state), `runtime/mod_game.c` (the Lua side). Tests: `tests/mod_events_test.py`,
`tests/game_watch_test.py`, `tests/game_field_test.py`, `tests/mods/test_game.py`.

## Events

| Event | Fields |
|---|---|
| `enemy.defeated` | `row` (the enemy's row), `family`, `kind` (the family, or a number of its own for an enemy without one) |
| `save.loaded` | |
| `zone.entered` | `zone`, `from` (0 for the first zone after a load) |
| `zone.moved` | `zone`, `from` (a move to another area by any route) |
| `city.entered` | `zone`, `from` |
| `fast.traveled` | |
| `party.wiped` | |

- `enemy.defeated` comes from the game's own defeat report, the one its squad tasks hear, so every defeat counts the
  same way whoever landed the blow. `family` is the enemy's family as the game counts it for its statistics (0 for an
  enemy it counts under none); `kind` is `family` when there is one, so a mod can tell a run of the same kind of enemy.
- `save.loaded` fires once the world is up with that save (a New Game counts as a load; switching mods in the Mods tab
  does not). Whatever a mod keeps for one save is reset here. A mod turned on while a save is up hears its first one at
  the next load.
- `zone.entered` fires when the party is in another zone than the last one it saw, on foot or not; `zone.moved` only
  for a move the game makes itself (a door, a story or mission warp, a map jump, fast travel), with the zone it
  started in, so walking across a border is not a move.
- `city.entered` fires when the party comes into New LA from the field, on foot, by Skell or flying; moving between
  its districts or out of it is no entry.

The game watch notices the last four only while a mod listens for one of them. The events need the game's 2.0.0 update,
where the hooks they come from were checked; on another build none fire. That build registers the capability
`game-events` (`docs/mod-state.md`, "Mods that need a capability"): a mod whose data needs its script names it, so on another
build it is not applied at all rather than half.

## Actions

The counts below are this build's; a script reads them in `host.limits`.

Every action is checked and queued (today 32 at most; a full queue refuses), then carried out at the start of a game
frame, today at most 8 a frame and at most 8 items added a frame (a give of more goes on over the next frames, and what is queued
after it waits), only while a save is up and settled: for about 2 seconds after a load or a fast travel they wait.
Actions asked for before a save load are dropped. Every action is refused on a game build without the frame hook
(anything but 2.0.0) and with `XCX_MOD_STATE=0`, since nothing would carry it out. A mod whose data half was switched
off in the Mods tab hears no event and is refused until the next start, when its script stops too.

| Action | Does |
|---|---|
| flag *name* *value* | sets a flag the mod's `mod.json` declares (`docs/mod-state.md`) |
| give *type* *id* *count* | adds an item through the game's own add, as a reward would (type 1-63 but 27, id 1-8191, count 1-99) |
| toast *text* | a notice card at the top left of the field, for 4 seconds, when the field is quiet |

A toast waits while the game's map, a menu, a cutscene or a movie is up, and while the game shows a notice of its own
in that corner; one that is up hides then too. Toasts show one at a time; at most 4 wait, and a fifth pushes out the
oldest (the log says so).

## What it costs

Measured with the real code (the Lua host's driver with `MOD_TEST_GAME=bench:N`, a fight with
`XCX_MOD_EVENTS_TEST=log`, and the watch's update timed on its own) on a desktop and a Steam Deck LCD.

Per presented frame, on the present thread (desktop):

| | Cost |
|---|---|
| no mod listening | about 0.1 us (a few atomic loads and four uncontended locks; nothing is read from the game) |
| a mod listening for a watched event | about 1.2 us (the zone: three reads of game memory, 0.4 us each) |
| a `zone.entered` listener too | about 1.2 us more (the zone, read again) |
| tracking a map jump (up to 15 s after one) | a few reads more for the party's position |

Per `enemy.defeated`, on the thread that fired it:

| | Desktop | Steam Deck |
|---|---|---|
| no mod listening | 3 ns | 10 ns |
| an action queued | 65 ns | 125 ns |
| 8 actions queued and one frame's drain | 0.6 us | 1.2 us |

The costliest frame is a give: each item added is a call of the game's own add, so a frame that adds its 8 took
0.13-0.23 ms on a desktop in the game (0.5 ms for the first give after a start).

A Lua handler runs on the mod thread, never the game's: a typical one (a count, a table lookup, an action) takes
3.2 us per event on the Deck, with the mod's memory at 33 KiB of its 1 MiB. In the game a desktop's handler ran
33-100 us after the defeat fired (mean 60 us), the queue and the wake included. These are measurements of one build,
not promises: a handler may hear an event later (during a load, or with many mods), and a mod is written for that.

### How many Lua mods

64 Lua mods run at once ([lua-mods.md](lua-mods.md)); the first 64 in `enabled.txt` start and the Mods tab and XCX
Setup refuse a 65th. Measured on the Steam Deck LCD (mod thread alone, the game not running; 3 runs each):

| Mods hearing a defeat | Start-up, light mods | Start-up, 160 KiB mods | Lua memory | Per event, light handlers | Per event, every mod near its floor |
|---|---|---|---|---|---|
| 16 | 1.5 ms | 8.6 ms | 0.5 MiB | 17 µs | 85 µs |
| 64 | 5.7 ms | 25 ms | 2.0 MiB (10 MiB at 160 KiB) | 89 µs | 300-370 µs |
| 128 (measured, not shipped) | 7.6-10.8 ms | 47 ms | 3.9 MiB (18 MiB) | 185-240 µs | 570 µs |

A light handler costs 1-2 µs, about 90 µs a mod at start. The game thread pays only the event's copy; the rest is the
mod thread's. Each game event gives its mods a pool of 24,000 Lua steps plus 1,000 per listener, and the mods before a
listener can't take its 1,000: a mod within that floor never misses an event, however many mods there are. The most
one event can cost grows with the listeners: at 64, 88,000 steps, about 0.35 ms on the Deck (64 heavy mods measured
250 µs). Lua memory has a cap for all mods together (32 MiB) besides each mod's 1 MiB.

Why 64 and not 128: 128 measured fine on the mod thread, but each Lua mod also has a row of about 15 KiB in the Mods
tab's views (a megabyte at 64), the worst event doubles, and the other limits a Lua mod meets (mod.json pages, status lines, the data merges) are 64 too.
A mod.json that names a script is a game-file mod as well, and 32 game-file mods are on at once: past them its data
half is left out, and its script then hears no game event (the log says why). Raising `MOD_LIMIT`
(runtime/mod_settings.h) also needs XCX Setup's `LUA_ON_MAX` (installer/mods.py), the Mods tab's text and
`MOD_GAME_OWNERS` (runtime/mod_game.h) to follow.

## Test keys

- `XCX_MOD_EVENTS_TEST` (`docs/testing.md`): `log` logs every event, and how long each took to reach the Lua
  handlers that heard it; `toast` also queues a toast on each defeat; `item:<type>:<id>` also gives one of that item at
  the first defeat.
