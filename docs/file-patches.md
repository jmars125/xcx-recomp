# File patches

A mod that changes one of the game's files (a script, a model, a layout) doesn't need to ship a changed copy of it,
which would carry the game's own content. It can ship a **file patch** instead: `romfs/<path>.xpatch` next to where the
file would go, for example `romfs/script/jp/tev025301.sb.xpatch` for `script/jp/tev025301.sb`. The patch says which runs
of the game's bytes go where and holds only the bytes the mod adds, so it carries none of the game's content. The
game's copy is read from its archive when the game opens the file, the patch is put on it, and the result is kept in
`<profile>/file-patches/` for the game to read instead (`runtime/file_patch.c`).

Data tables (`bdat/...`) are not patched this way: they are merged, and a mod changes some of their rows with a JSON
table of only those rows ([bdat-merge.md](bdat-merge.md), "Tables of only some rows"). A `.xpatch` of a data table
is not used, and the log says so when the mods are read.

## Making one

```
python tools/file_patch.py make <the game's copy> <your changed copy> <path>.xpatch
python tools/file_patch.py check <the game's copy> <path>.xpatch
python tools/file_patch.py apply <the game's copy> <path>.xpatch <out>
```

The game's copy is the file as the game's archive holds it, unpacked from `sts.arh` / `sts.ard` with an archive tool
for the game; `make` and `check` need the same copy the game has, or the patch is refused in game.

`make` copies every run of 8 bytes or more that the game's copy has, from wherever it sits there, so the bytes a patch
adds never hold such a run of the game's file. `check` says whether the patch applies and how long the longest run of
its added bytes that the game's copy has is (under 8, or it fails). `apply` writes the file a patch makes, what the
game will read. On made-up files with 50 edits, `make` takes 0.8 s for a 2 MB file and 4.7 s for a 10 MB one, holding
about 100 bytes of memory per byte of the game's copy (260 MB for 2 MB); `check` takes 1.3-2.5 s and 7.5-17 s,
holding up to about 85 bytes per byte (180 MB for 2 MB, 1 GB for 10 MB).

## Rules

- **A patch is for one copy of a file.** It names the size and a hash (FNV-1a, 64 bits) of the game's copy it was made
  from, and of its result. A patch made from another copy (another game version) is not used: the game reads its own
  copy, and the log says why.
- **The top mod wins.** When several enabled mods patch one file, only the highest one's patch in the mod priority
  list is used, and the log says how many were left out: patches made from the game's copy can't be put on one
  another. A higher mod's whole copy of the file is used instead of a lower mod's patch, and a higher mod's patch
  instead of a lower mod's whole copy. A mod that ships both a patch and a whole copy of one file gets its patch used.
  When the top patch can't be used, the top whole copy below it is read (the same mod's or a lower one's), or the
  game's own copy when there is none.
- **Files of the game's archive** (`sts.arh` / `sts.ard`, where most of the game's files are). A patch for a file the
  archive doesn't have is not used.
- **When it applies.** A patch is read when the game opens its file. A mod turned on, off or updated while the game
  runs applies to the files the game opens after that, as a whole copy does; what it has already loaded stays until it
  loads the file again. A result already in `<profile>/file-patches/` with the size and hash the patch names is used as it
  is, without writing it again; a missing or damaged one is made again.
- **Results stay until deleted.** `<profile>/file-patches/<mod id>/<path>` keeps the result of every patch used, also
  after its mod is removed or disabled. The folder can be deleted at any time, also while the game runs: the results
  still needed are made again when the game next opens their files. A write cut short (the game closed or crashed
  while writing) can leave a `.tmp` file beside a result, which is never read and can be deleted with the folder.
- **Older builds ignore patches.** A build from before file patches reads the game's own copy and says nothing; a
  patch of a format version the build doesn't know is refused and logged, and the copy below it is read.
- **A patch that can't be used is tried once.** One that can't be read, was made from another copy, is damaged or
  whose result can't be written (on Windows also a result whose full path passes about 250 characters, or one the game
  still has open from before its mod was updated) is logged once,
  and the copy below it is read until the mod list or the mod changes. Only a patch tried before the game's archive is
  readable is tried again at the next open.

## Layout

Little-endian: `XPAT`, u32 version (1), u32 size and u64 FNV-1a of the game's copy, u32 size and u64 FNV-1a of the
result, then operations to the end of the file: `1` = copy (u32 offset, u32 length) from the game's copy; `2` = add
(u32 length, then the bytes).

## Cost

The first open of a patched file in a start reads the game's copy from the archive and checks its hash. Then, at the
first start after a mod is installed or updated, the patch is put on it and the result written and flushed to disk:
3.5 ms for a 100 KB file and 9-10 ms for a 2 MB one, measured on made-up files with the archive read left out. At later
starts the result written before is read and checked instead: 0.4 ms and 5 ms. Later opens in the same start only
check that the result is still there (a file-system lookup, about 0.07 ms, at the archive's claim and again at the
open). A patch being made holds up only the thread opening that file: opens of other files on other threads go on. Files without a patch cost nothing when no enabled mod ships a patch, and one more map lookup when
one does.
