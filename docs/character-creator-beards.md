# Character creator: Mustache and Beard styles

What the Mustache and Beard rows of the creator's Hair tab do with the facial hair head mod installed, how the game draws and stores facial hair, and what the hooks cost. The head mod itself is in [facial-hair-mod.md](facial-hair-mod.md); hairstyles and the creator's UI object are in [character-creator.md](character-creator.md). All addresses are offsets in the 2.0.0 `main`.

The hooks (`recomp/avatar_beard.py`, `runtime/avatar_beard.c`) exist only in builds lifted with `gen.py --avatar-hair-hook` from the 2.0.0 `main`. They cover the creator alone: the field (the avatar after the creator) shows the game's own facial hair, with the mod's numbered styles off.

## What the player gets

With the mod installed and enabled, every male face (0 to 6) has both rows, and the Mustache grid holds none plus one item per mustache style, the Beard grid none plus one item per beard style. The counts are the `upper` and `lower` lines of the mod's `facial-hair-styles.txt`, limited to 4 and 8 (the most `tools/beard_mod.py` builds). Style n is the same shape on every face ([facial-hair-mod.md](facial-hair-mod.md), "The style list").

- The cursor on an item shows that style on the avatar; A picks it and the game's check mark moves to it. B, another category, another tab and opening the grid again keep the pick, and the grid opens with the cursor on it.
- Icons: every style item shows the game's own icon of the face's second item (its own facial hair). There is no picture per style and no number. The rows are usable without pictures because the avatar shows the item under the cursor; telling styles apart in the grid needs the cursor. Pictures per style come later.
- Female faces, and every face without the mod, have the game's own rows.

Without the mod the game's `HigeType` per male face is 0, 1, 1, 2, 2, 2, 2 (0: no facial hair rows, 1: Beard only, 2: both), so faces 0 to 2 lose rows the mod gives them.

## How the game draws and stores facial hair

- A head's facial hair is named components: `higeUA` to `higeUD` for the mustache, `higeDA` to `higeDD` for the beard. The game draws such a mesh only while its component's float is 1. The model controller's facial-hair loop (`main+0x32c8a4`, controller in x0) finds the components by name and the setter `main+0x962e24` stores the float (x0 the finder, w1 the index, s0 the value; entries of `0xb0` bytes at the finder's `+0x10`, the float at `+0xa4`, the count at `[finder]+0x74`).
- The choice is two bits of the avatar record, byte `+0x57` bits 5 (Mustache) and 6 (Beard): on or off, no style number. The creator's words are `UI+0x714` and `+0x718`; the record loader (`main+0x769ee0`) sets them to 0 or 1 on every apply.
- The grid's item loop (`main+0x76dd90`) loops over a vector of item ids, two for these grids. The pick handler (`main+0x778b90`) stores the picked item in `UI+0x714` or `+0x718`.
- The category list asks the face's `HigeType` (reader `main+0x5461e8`, return address `main+0x76d814`) to decide which rows the face has.

The mod adds numbered components `higeU<n>` and `higeD<n>` to the seven male heads. They start at 1, and the game never sets them.

## What the hooks do

- **Rows.** Asked by the category list, a male face's `HigeType` is 2 while the mod's manifest has styles.
- **Grids.** After the `ldp` that loads the id vector's begin and end, the end moves so the loop runs once per item; an item past the vector gets the vector's second id, which is where its icon comes from.
- **Picks.** The pick handler's item is kept. The creator UI's update writes it back to `UI+0x714` and `+0x718` (the record loader collapses them), which keeps the check mark and the grid's cursor on it.
- **Preview.** While a Mustache or Beard grid has the focus (`UI+0x758`), the update reads the grid's cursor. When the item the avatar should draw changes, it sets bit 2 of the controller's dirty word (`+0x2c0`; controller `[[[UI+0x69b30]+0x28]+0x7e8]`) so the facial-hair loop runs again. A new controller (after a hairstyle or colour change) counts as a change.
- **Components.** Each time the loop sets a `hige` component, the hook sets the head's whole list: on the creator's avatar the numbered component of the item picked or under the cursor is 1 and every other `hige` component is 0, the game's own included. On any other model the numbered components are 0 and the game's own are left to the game, so a hired avatar or NPC on the same head file never shows every style at once.
- **Records.** The record loader's hook tells a preset, an edit and a saved avatar apart. A record that differs from the last in at most 6 bytes (a slider step) is the player's edit and keeps the picks. The first record that differs in more after the base selection is the preset the player chose and starts with what it says: a face's own style (faces 3 to 6) or style 1 when its bit is on. Any later record that differs in more is a saved avatar, which gets its line of the picks file, or the same avatar with another hairstyle, which keeps the picks. Records the game loads while the cursor is on an item are previews and change nothing.
- Going back to the base selection clears everything.
- With the test hooks on, test key `XCX_BEARD_TRACE=1` logs the picks, the records loaded, what the avatar draws, and every 600 ticks how often the hooks ran.

## The picks file

`<profile>/facial-hair.txt`. The first line is `xcx-facial-hair-sidecar 2`, then one line `<key> <Mustache style> <Beard style> <styles>` per avatar, the line used the longest time ago first. The key is an FNV-1a hash of the avatar record (the `0x94` bytes at `UI+0xac`) without the two on/off bits. The styles are the `styles` line of the mod's manifest when the picks were made ([facial-hair-mod.md](facial-hair-mod.md), "The manifest"); both are 16 hex digits, and styles of `0000000000000000` are not known.

- A file that starts with `xcx-facial-hair-sidecar 1` (from earlier builds: lines without the styles) is read as lines of unknown styles and written as version 2.
- A saved avatar whose line has other styles than the installed mod's keeps its line as it is and wears no style until the player picks one, which replaces the line. One log line says so. A line of unknown styles is worn, and takes the installed mod's styles.
- A manifest without the `styles` line (a mod built before it) makes every line count as the mod's, with one log line a run.

- A change (a pick, an edit of an avatar that wears a style, a saved avatar's line moved last) is written once a second passed without another (60 ticks, checked by the creator's update), when the creator closes (the first present after it is gone) and when the game exits (the window closed, the game's own exit, the end of a `--seconds` run).
- A line the file has is never renamed, since a saved game can hold the record it is for: an edit of that avatar adds a line, and the 512-line limit bounds the file. Only a line this visit added and that is not written yet takes the edit's key, so a slider dragged in one go leaves one line.
- It holds at most 512 lines. A new line beyond that drops the one used the longest time ago, with a log line.
- A file this build cannot read whole is left as it is, and the picks of that run are not kept (one log line): another first line, more than 512 lines, a file that exists but cannot be opened, or a read that fails partway. Lines that are not ours (another shape, a style above the limits) are skipped and dropped at the next write.
- Limits: two avatars whose records differ only in the two bits share a line. An avatar saved from the creator's save list less than a second after a pick, and edited before that pick is written, loses its line to the edit's key.

## What the hooks cost

| Hook | Runs | Cost |
|---|---|---|
| Component setter entry `main+0x962e24` | each time any model's controller sets a named head component: when a model is built and when its dirty bit is set, not per frame | a name that is not `hige*`: three loads and a 4-byte compare. A `hige*` name: one pass over the head's components (a few dozen) |
| Facial-hair loop entry `main+0x32c8a4` | once per loop run | one thread-local store |
| `HigeType` reader entry `main+0x5461e8` | each call of the reader | one compare of the return address |
| Grid item loop, after two instructions per grid | while a Mustache or Beard grid is built | one call per item |
| Pick handler, record loader | once per pick or apply | a record hash; no file access |
| Creator UI update `main+0x768d50` (`runtime/creator_ui.c` calls `avatar_beard_tick`) | each frame while the creator is up; never otherwise, since it is the creator's own update | without the mod: two atomic loads and a compare. With it: about twenty loads, and the picks file's write a second after a change |
| Each present (`runtime/boot.c` `rt_frame_presented` calls `avatar_beard_present`) | every frame | one atomic load; the picks file's write once, at the first present after the creator closed with a change not written |

The manifest is read once at start and again only when the enabled mods change (`romfs_mods_generation`).

## A mod without the hooks

The numbered components start visible, so the head mod on a build without these hooks would show every style at once on every male head. On such a build `runtime/romfs_mods.c` keeps a mod folder that holds `facial-hair-styles.txt` in the enabled list but does not serve its files: `romfs_mod_declines` and `romfs_mod_file` leave them to the game's archive, so the game reads its own heads, and the other mods' files are served as usual. The log says `... is a facial hair head mod, and this build has no facial hair hooks: the game reads its own heads`.

The build says whether it has the hooks through `avatar_beard_hooks_built()`. The runtime library is built before any game is lifted (`tools/build_game.py --make-runtime-lib`), so `romfs_mods.c` holds only a weak copy that returns 0. `gen.py` adds a copy that returns 1 to `main_table.c` when it lifts the verified 2.0.0 `main` with `--avatar-hair-hook` (`recomp/avatar_beard.py`, `TABLE_TEXT`). The install step compiles that file next to the generated code, and the linker takes it over the weak one. When the flag is given but `main` is not the verified 2.0.0 one, `gen.py` leaves the function out and prints why. A lift whose `--modules` leaves out `main` keeps the `main_table.c` of the last lift of `main`.
