# Skell flight music

Xenoblade X switches the field music to the Skell flight theme every time you lift off, even for a short hop, and
restarts the continent's music again when you land. **Skell flight music** lets the area's own field music keep
playing when you fly. It is a row on the F1 menu's Sound tab and a key in the `[audio]` section of `xcx.ini`. It
needs game version 2.0.0: on another version the row stays in the menu, grayed out with "Needs game version 2.0.0.".

| Row | Key | Values | Default |
|---|---|---|---|
| Skell flight music | `skell_flight_music` | `original`, `keep_area` (*Keep area track*) | `original` (*Original*) |

An unknown word means Original. A change takes effect the next time the game updates the flight track: when you take
off, when you land, or when a flight-track refresh runs (such as leaving a fight). Turning it to *Keep area track*
while already airborne keeps the flight theme until the next update. Nothing is saved and no game file changes.

## How it works

The Skell flight theme plays on the music manager's field layer (Layer 0), not on the battle layer. While no fight is
running (`DIR_FLAGS` bit 0 is 0), the battle director checks whether the player is flying in a Skell
(`main+0xdd9d4`) and keeps that state in `DIR_FLAGS` bit 7 (`0x80`) and `+0x25c`. Whenever that state flips, it calls
`main+0xe0ad4` with the flying state in `w1`. Two other small wrappers (`main+0xe0ac8` and the virtual thunk
`main+0xe0bc8`) call `main+0xe0ad4` the same way, reading `DIR_FLAGS` bit 7; nothing else calls it.

`main+0xe0ad4` clears the director's flight track buffer (`+0x1d8` / `+0x258`) and sets `DIR_FLAGS` bit 6 (`0x40`)
so `main+0xdd9d4` refreshes Layer 0. If `w1` is 1, it looks up the flight theme in the battle music table (BDAT table
199) and writes it to `+0x1d8` / `+0x258`; if `w1` is 0, it returns with the buffer empty, and `main+0xdd9d4` picks
the area's normal field track (`+0x154` / `+0xd0`) instead. When `main+0xdd9d4` passes Layer 0 to the music manager
(`main+0xdbe28`), `main+0xdbfb0` compares the incoming track name against the one already playing (`+0x44`) and only
restarts playback when they differ.

An entry hook on `main+0xe0ad4` sets `w1` to 0 (`c->x[1] = 0`) at *Keep area track*. The flight track buffer is
cleared and Layer 0 stays on the area's own track, so taking off and landing leave the field music playing without
restarting it.

The hook is at `recomp/flight_music.py` (site checked against the 2.0.0 build's instruction word; another build gets
none) and the code is `runtime/flight_music.c`.

## Cost

- The flight hook runs only when flying state changes or refreshes (`main+0xe0ad4`), not every frame. It reads one flag
  of ours and, at *Keep area track*, clears one argument register (`w1`).
- Every frame, one compare of the settings' version number.

Nothing in game memory is written at Original.

## Limits
- The setting affects only Layer 0's flight theme; battle music, Tyrant music, Overdrive music, and event music follow
  their own rules.