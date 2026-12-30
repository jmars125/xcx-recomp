# The character creator's 8-row category list

The category list on the left of every character creator tab holds at most 7 rows. A tab with 8 categories (the
hair tab with a Modify row, for example) can't show them all. The runtime can make the list's layout 8 rows tall:
when the game loads the layout, it serves a copy built from the game's own file that has room for an 8th row
(`runtime/creator_layout.c`). Nothing is shipped and nothing has to be installed.

The copy is served only while a caller wants it: `creator_layout_want(1)`, or `creator_layout_want_when` with a function
that is asked at each lookup of the list's layout. The hair tab's Modify row uses the second (`runtime/creator_modify.c`):
it wants the copy while an enabled mod has the feature `creator-hairstyles`. Without such a mod, or in a build without the
creator's hooks, the game reads its own file.

## What it does

- **When:** at the first load of the list's layout in a run, if the 8-row list is wanted. The game loads the layout
  when the creator opens, so a change of the switch or the mod applies from the next time the creator opens. The switch decides
  when the game looks the file up: a lookup already answered is served even if the switch goes off before the file is
  opened.
- **Where the copy goes:** `<profile>/creator-layout/parts04-<hash>.wilay`, named after a SHA-256 of the game's copy
  and the edit's version, about 25 KB. The copy is made again each run and compared with the file there: the same
  bytes are used as they are, anything else is replaced, so nothing is served unchecked. A game update or a new edit
  version makes a file with a new name; the old ones are not removed.
- **Cost:** without the creator's hooks, one atomic load per RomFS open the game makes. With them: a length check
  per archive lookup no mod takes, the mod check at a lookup of this one file, and once per run, at the creator's
  first open with the list wanted, a read of the game's 22 KB file, a SHA-256, the edit and a compare with the copy
  on disk (a write only when it differs), on the thread that looks the file up.
- **Mods win:** an enabled mod that has the file (a whole copy or a file patch) is served instead, the list keeps
  7 rows, and the hair tab has no Modify row.
- **Anything unexpected is left alone:** the edit checks every read against the file's size, and a file that is not
  the layout it expects (another game version, a mod's copy) is not changed. The game then reads its own copy. The log
  says why, on a line that starts with `creator layout:`.
- **Other tabs look the same.** Every tab uses this layout; the labels they play (`lay01` to `lay05`) show what they
  showed before.

The serving goes the way the panel layouts for mod regions go (`runtime/region_layout.c`):

- `rom_archive_find` reads the game's copy from `sts.ard`;
- `creator_layout_want` adds its claim to `romfs_mods.c`'s list of other parts' claims (`romfs_mods_claim_also`),
  which is asked with or without mods installed and claims the file in the archive hook only once the copy exists, so
  the game never opens a `rom:/` path with nothing behind it;
- `fs_host.c` opens the copy when no mod has the file.

## The layout file

The list is `/ui/image/10020_avatarmake_parts04.wilay` in `sts.ard` (21,827 bytes, magic `LAGP`, version 10003). All
offsets in the file are relative to the start of their section, so the edit appends new data at the end and points the
existing offsets at it; nothing in the file moves. The open-source xc3_lib reads the container for its images and
names the rest `unkN`. The parts the edit uses:

- **Symbols** (header word at `0x3c`): (offset, count) of 28-byte records, here `top`, `mc_Top`, `mc_List07` to
  `mc_List01`. A record: 0, children, frame labels, display list, rect items, frame info, name; all relative to the
  section.
  - Children are (flags, track << 16 | 0xffff). `mc_Top` has the window, the blur and the seven rows.
  - `mc_List06` to `mc_List01` are copies of `mc_List07`'s record: instances of one row symbol.
  - The display list holds (flag, slot, slot, instance) per child and the slots that are rows.
  - Frame labels are 44-byte records (id, data offset, name offset from the data, length in seconds). A range label's
    data has its first and last frame at +12 and +14: `lay01` 0-4, `lay02` 5-9, `lay03` 10-14, `lay04` 15-19, `lay05`
    20-25.
  - The section's word 2 points to an instance table (a header, then one 8-word record per instance) and word 3 to a
    list of instance numbers.
- **Tracks** (header word at `0x18`): one per child of a symbol's timeline, (offset, count) of 0x40-byte records. A
  track holds a key count, key frames (u32), position values (two floats each), a second channel (scale pairs or
  colors), one index byte per key into each channel, the channel count, a kind, the last key frame and the end frame.
  A value is stored once and the keys pick it by index.
- **The window** (`rect_Window`) has keys at frames 0, 5, 10, 15 and 20 with a y scale of 0.700, 0.895, 1.090, 1.285
  and 1.480: one step of 0.195 per row. The blur steps 0.119. Rows 4 to 7 have two keys, hidden (color `0x00ffffff`)
  from frame 0 and shown from frame 5, 10, 15 or 20; rows 1 to 3 have one key. The rows are 0.1386 apart.

The edit adds:

- a track and an instance `mc_List08` (a copy of `mc_List06`'s record) under row 7;
- keys at frame 25: 8 rows, the window and the blur one step taller, `mc_List08` shown below row 7;
- keys at frame 30: the same window, `mc_List08` in row 1's place and the seven rows one row down;
- the labels `lay06` (25-29) and `lay07` (30-35). `lay05` now ends at 24, where nothing changes.

## Using the 8th row

The addresses below are in the main module of update 2.0.0, build `EC4ED46BBC4A9EBB`.

The game's list widget keeps 7 rows, and that can't change in place:

- Its pane buttons are a fixed array of 7 (56 bytes each) at `+0x1c0`, with the count right after it at `+0x348`.
- Its row data is 7 x 0x90 bytes from `+0x4d0` (each row's pointer at `+0x88`).
- It lies inside the creator's UI object (`ui + 0x2058`, pointed to by `ui + 0x2918`).

Its init (`main+0x5ad0a0`) binds `mc_List01` to `07`, `main+0x5ad2d0` builds each row's data from its pane's part, the
layout call (`main+0x5ad99c`) plays `lay%02d` with clamp(n, 3, 7) - 2, and the row drawer (`main+0x5ad610`: widget,
row, cursor row) draws item n into pane `mc_List{n+1}` with row data n.

So a tab with 8 categories keeps a window of 7 of them in the widget, and after the layout call:

- plays `lay06` while the window is on rows 1 to 7, or `lay07` while it is on rows 2 to 8, so the seven bound panes sit
  where their items belong and `mc_List08` takes the row the window leaves out;
- draws that row into `mc_List08` with the game's own row drawer, called for row 7 with an item vector that has the
  item at position 7 and, in place of row data 7 (`widget + 0x948`, outside the widget), row data built on
  `mc_List08` the way `main+0x5ad2d0` builds the others. Both are put back right after the call;
- destroys that row data with the widget (its destructor is `main+0x5ad3f0`).

`runtime/creator_modify.c` does this for the hair tab. It asks `creator_layout_file` first and adds no 8th category when a
mod's copy or the game's own file is served; if the pane is missing all the same, it builds the list again without it.
