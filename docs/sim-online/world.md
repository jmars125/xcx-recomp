# The shared world

The room's creator owns the world ([session.md](session.md), "the owner"). This page is about what its game gives the
other games so that every player sees the same Mira: so far its clock and its weather. Code: `runtime/coop_world.c`,
and the messages in `runtime/coop_game.c` (`world_share`).

## What the game does in a mission

In an online mission the host's game sends both itself:

- **The clock.** The set-time routine main+0xed8b0(hour, minute, flag) sends session message 0xd when its flag is set
  and the game is the host of a session (main+0xeda60). The other games' message handler (main+0x44266c, case 0xd at
  main+0x442708) calls main+0xed8b0(hour, minute, 0). The clock is the float at `*(main+0x1d56048) + 0x30`, 1800 a game
  hour, behind its "constructed" byte at `*(main+0x1d56040)`.
- **The weather.** The weather routine main+0xe2964 sends message 0x28 (area, row, type, duration) when it changes the
  weather (main+0xe2a3c). The handler (case 0x28 at main+0x442f30) calls main+0xe4110(manager, area, row, type,
  duration) on a game that is not the host. The weather lottery does not run on a game that is in a session and is not
  its host (main+0xe42a4, main+0xe45cc). The manager is `*(main+0x1df5970)`; the type showing is the word at
  `*(manager + 0x18) + 0xc`.

Both messages are records of an online mission's own state, which a session in the open world does not queue
(main+0x4568d0, [players.md](players.md)), and a mission sends them once at its start, when every player loads the same
place.

## What co-op does

Two different saves stay together for hours, so the creator's game sends the two values itself, as a state message in
the `WORLD` domain (domain 1, type 1: a u16 minute of the day and a u16 weather type), to each other game in the
session, at once when the weather changes or the clock jumps, and once a second besides. It needs no answer: a newer one
replaces one that waits, and a game that joins late has it within a second. A `WORLD` message is taken only from the
creator's station, which the pair's own key proves on `dtls` ([link.md](link.md)), and never by the creator.

Another game gives the values to its world once its player stands there, with the two routines the game's own handlers
call: main+0xed8b0(hour, minute, 0), whose flag 0 sends nothing on, and main+0xe4110(manager, 0, 0, type, 0), which
reads only the type and the duration (0: at once). It applies only what differs:

- a clock two or more minutes away, the shorter way round midnight. Two clocks that run at the same rate are a minute
  apart around each minute's turn, and a set-time call runs the game's time listeners;
- a weather type other than its own; type 0 (no weather yet) is never applied.

A value the game does not take, as during a load, is tried again a second later, not every frame.

The answers for the weather and the clock that 4b gave ([provider.md](provider.md)) are gone: the joined game's lottery
is off, as in a mission, and its weather is the creator's. After the session each game's own clock and lottery go on
from where they are.

## What is tested

`tests/coop_game_test.py`, `world_state`: the creator sends to every other game, again after a second and at once when
the weather changes or the clock jumps, not for a clock that runs on, nothing after the room ended; a joiner beside
another joiner takes the values only from the creator, not while its player is out of the world, sets only what
differs (a minute apart, round midnight, weather 0, an older message), tries a value the game did not take again once
a second, and takes nothing after the end.

In the game (two copies on one PC, loopback): the joiner started at 18:30 with another weather and showed the host's
time and weather within a second of joining, and both clocks stayed within a minute of each other.
