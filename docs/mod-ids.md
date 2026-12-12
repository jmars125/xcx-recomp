# Numbers handed out to content mods

A content mod adds things the game finds by number: a map region (its id is a row of `FLD_FieldNameList` and a byte
of the world raster), a mod flag ([mod-state.md](mod-state.md)), a survey reward's claimed index, a FrontierNav site's
number, a new row of a table other tables point at by row id (a place name's text, a name condition, a landing spot,
a location, a probe list row). An author picks such numbers
by hand from the free ones, and two authors who never heard of each other pick the same ones. The data table merge
([bdat-merge.md](bdat-merge.md)) would then take their rows for the same rows and keep one: the second mod's region
loses its name, its rewards or its flags, or both mods share them.

So each mod names those things in its `mod.json`, and the recomp gives every name a number no other enabled mod has.
The mod's files use the names (`"@region:ashen-reef"` in a cell, `"$name"` on a row it adds); the game only ever sees
the given numbers. A name can't clash: it is the mod's own. A mod with a `mod.json` that numbers something it adds is
not loaded ("Only names for what a mod adds", below).

## For mod authors

`mod.json` ([mod-state.md](mod-state.md) has the rest of the file):

```json
{
  "id": "ashen-shoal",
  "regions": [ { "name": "ashen-shoal" }, { "name": "ashen-reef" } ],
  "flags":   [ { "name": "discovered/ashen-reef", "type": 1 } ],
  "rewards": [ { "name": "ashen-reef/5" } ],
  "rows":    [ { "table": "FLD_NameCondition", "name": "cond/ashen-reef" },
               { "table": "<F05B0D47>", "name": "name/ashen-reef" },
               { "table": "<D12FB959>", "name": "loc/ashen-site" },
               { "table": "SEG_ProbeList", "name": "probe/ashen-site" } ],
  "sites":   [ { "name": "fn/ashen-site" } ]
}
```

No entry has a number: the rows the mod's tables add for its regions, sites and rows say `"$name"` ("Names in place
of numbers", below), and its cells say `"@kind:name"`.

- **Regions** (given 24 to 255: past the game's 24 segment slots, ids 0 to 23, and within a byte of the world raster):
  the region's `FLD_FieldNameList` row says `"$name"`, its region-named tables are named
  `"SEG_TerminalZone@region:<name>"` (and the others below), and its world raster cells come from paint files
  ([region-paint.md](region-paint.md)). Ids 80, 90 and 100 are never handed out: the game's zone table
  (`gimmick/world_info.bin`) keys story versions of its zones by them, so a region with one of those ids would load
  that version's placement files. `"after"` or `"before"` (optional) places it in the map's lists next to a game region
  or another region ([regions.md](regions.md), "Placing a region in the lists"). A region of the game's that the mod
  takes over says which: `{ "name": "harbor", "game": 20 }`, a number under 24 (a row of the game's region list,
  [regions.md](regions.md)). It is the mod's land as it is, never handed out or moved, and the mod's files say 20 for it, as
  for anything of the game's, not `@region:harbor`. A `"game"` of 24 or more is left out with a line.
- **Flags** (given 0xC000 to 0xFDFF: 0xFE00 to 0xFEFF are the mod regions' own discovery flags, 0xFE00 + the region id,
  [regions.md](regions.md)) and **rewards** (given 0x8000 to 0xFFFF): used through `@flag:` and `@reward:` cells
  (below).
- **Sites** (given 110 to 143): a FrontierNav site's number is its row of `FnetVeinList`, which the game's FrontierNav
  keeps 144 of (its own sites are rows 0 to 109). The `FnetVeinList` row the mod adds says `"$name"`. Its location row
  and probe list row are `rows` (below).
- **Rows**: a row the mod adds to a table of the game's that other tables point at by row id (not `FLD_FieldNameList` or
  `FnetVeinList`, whose rows are `regions` and `sites`). `table` is the table's name or `<8 hex digits>` (its hash).
  The row says `"$name"`, and cells point at it with `"@row:<name>"`. Rows of a table of the mod's own need no entry
  ("Rows of the mod's own tables", below).
- Names: as in [mod-state.md](mod-state.md) (at most 95 bytes, no quote, backslash or control character), and no
  space at either end. A name is the mod's own: two mods may both have a region called `isle`.

In a JSON table ([bdat-merge.md](bdat-merge.md), "Tables as JSON", a table of only some rows included), an integer
cell may hold **`"@kind:name"`** instead of a number (`"@region:ashen-reef"`, `"@flag:discovered/ashen-reef"`,
`"@reward:ashen-reef/5"`, `"@row:name/ashen-reef"`, `"@site:fn/ashen-site"`): the number that name was given. A JSON
table may also say which table it is with a **`"table"`** key, the name in which may end in a name of the same kind:
`"table": "SEG_TerminalZone@region:ashen-reef"` is the table `SEG_TerminalZone26` when Ashen Reef was given 26. A
table named that way that the game doesn't have is a new table of the mod ([bdat-merge.md](bdat-merge.md), "New
tables"). A name neither the mod's `mod.json` nor a row of its own tables (below) has leaves that table out, with a
line.

### Names in place of numbers

In a JSON table of only some rows (`"patch": true`, [bdat-merge.md](bdat-merge.md), "Tables of only some rows"), a row
with **`"$name": "<name>"`** is a row the mod adds: the region (in `FLD_FieldNameList`), the site (in
`FnetVeinList`) or the row of that table its `mod.json` names. The table says which kind. A location
menu row (`<06FBB0CF>`) names the location row (`<D12FB959>`) it goes with. The row goes at the end of the mod's
copy, as an added row does, and the merge puts it at the number its name was given. Such a row has no `$id` and a key
of its own; a name no entry of that table declares (or that got no number), a name on two rows, or a row of a whole
table the game has (one without `"patch"`) leaves that table out with a line. A mod whose copy of a table adds rows,
none of them by the name an entry gives, gets a line for that entry.

```json
{ "patch": true, "rows": [
  { "$name": "cond/ashen-reef", "ID": "ashen_reef_cond", "<B5FBED01>": "@row:name/ashen-reef", "<3D6B02F6>": 1 } ] }
```

### Rows of the mod's own tables

A new table of the mod's own (a region's hexagons, its markers) has no rows of another mod's, so its rows need no entry
in `mod.json` and no number: rows without `"$id"` are numbered from 1, as they stand in the file. A row other rows point
at says `"$name"`, and any integer cell of the mod's JSON tables for the same game file (here `bdat/common.bdat`) can
then say `"@row:<name>"`, whichever of those tables is read first:

```json
{ "table": "SEG_TerminalZone@region:ashen-reef",
  "schema": [ ... ],
  "rows": [ { "ID": "ashen_hex_1", ... },
            { "$name": "hex/reveal", "ID": "ashen_hex_2", ... } ] }
```

A name is one name in the whole mod: one that `mod.json` gives a row, or that a table earlier by file name has already,
leaves the later table out with a line. Either every row of a table has a `"$id"` or none has. `"$id"` is for an older
mod, one without a `mod.json` (next).

### Only names for what a mod adds

A mod with a `mod.json` that gives something it adds a number of its own is **left out whole**: none of its files are
loaded, its row in the Mods tab is gray, and one line there and in the log names the file and what to write instead (the
first such file by name, and how many more). A second mod could have picked the same number, and half a region mod would
be worse than none. `"requires"` ([mod-state.md](mod-state.md), "Mods that need a capability") is looked at first: a mod
whose requirements aren't met says that, and its files aren't read.

| Not loaded | Write instead |
|---|---|
| `mod.json`: `"id"` on a region, flag, site or row, `"index"` on a reward, `"refs"`, a region as a bare number | the `"name"` alone |
| `mod.json`: a region of the game's as `"id": 20` or `20` | `{ "name": "harbor", "game": 20 }` |
| a row past the end of a table of the game's (`"$id"` in JSON, or in a whole copy of the file) | a `"patch"` table's row with `"$name"`, or with only its key when nothing points at it |
| `"$id"` in a table of the mod's own, or such a table in a whole copy of the file | JSON rows without `"$id"`, with `"$name"` where something points at them |
| a table named by a region's number (`SEG_TerminalZone24`) | `"table": "SEG_TerminalZone@region:<name>"` |
| a mod region's id in a region column or a paint file | `"@region:<name>"` |
| a flag from 0xC000 up in a flag column; a reward's mark from 0x8000 up; a site from 110 up; an added row's number in a column that points at rows, or an added enemy's in a spawn group | `"@flag:"`, `"@reward:"`, `"@site:"`, `"@row:"` and the name |
| the world raster (`zone/zone0001.atr`) as a whole copy or a `.xpatch` that holds a mod region's id | paint files ([region-paint.md](region-paint.md)) |
| the zone table (`gimmick/world_info.bin`), whole or patched, with more rows than the game's or a mod region's | the region's set ([regions.md](regions.md), "Region sets") |
| a whole `.gimk` file in a region set's folder | its records as JSON ([placement-files.md](placement-files.md)) |

Numbers of things the game has are fine everywhere: rows edited by `"$id"` or left out of a whole copy, the game's
regions, zones, enemies, flags and items, a raster or zone table that only changes the game's own regions, whole
placement files of the game's zones. So are positions and map pieces, which hold no such numbers.

How a number is told from a value: only columns known to hold that kind are looked at, since the same numbers are
prices, damage and experience elsewhere. The region columns are the ones named `zone`, `ZoneID`, `zoneID` and
`zone_id`; the flag columns are 15 names (`flg`, `flag`, `Flag`, `flg_open`, `active_flag`, `flg_evt_stat`,
`prc_get_flg`, `RefFlag1` to `RefFlag3`, `ClearCheckflg`, `ArrivalCheckflg`, `count_flg`, `UnlockFlag`, `flagname`)
and `flag_index` of `SYS_ClearRewriteFlags` (`STRICT_FLAG_COLS` in `runtime/bdat_merge.c`); the row columns are the
known pointers into `FLD_NameCondition`, the place names, locations, `SEG_ProbeList`, the enemies (`CHR_EnList`),
their names and their Enemy Index entries (`STRICT_REFS` and `ROW_REFS` there). (`S_FLG_MIN` and the like hold how far
the story is, not a flag.) A number in a column not listed is not noticed, and stays what the mod wrote.

The check reads the mod's data tables, paint files and records once when the enabled mods change (at start, or on the
frame of a click in the Mods tab). A mod with only names costs about 2 ms with its map pieces. The game's own table
file is read too when a mod has rows with a `"$id"`, numbers in a column that points at rows, or a whole copy (about
10 ms for a whole `common.bdat`). Before the game has mounted its files such a mod can't be told yet: it is looked at
again as soon as they are there, before any data table is served.

**A mod without a `mod.json`** (one made before all this, or for other loaders) is never left out for its numbers. When
it adds rows to the game's tables by number, the merge report and the Mods tab have a caveat saying how many and where:
another such mod may add its own under the same numbers.

## How numbers are given

- A name keeps the number it was given at an earlier start for as long as no other mod holds it, also while its mod
  is off. So the numbers stay the same from one start to the next, a save made with a mod finds its regions where they
  were, and adding a new mod never moves another mod's numbers.
- Then the rest get the first free number of their kind, in Mod priority order among names new to the records.
- A row is numbered from where its table ends: past the game's rows and past every row an enabled mod
  adds to that table without declaring rows of it (a mod without a `mod.json`, such as one with a whole copy of the
  file, whose rows keep their ids). Before the first data table is merged (at start-up, or for a merge made ahead),
  the files those rows' tables belong to (the files of the mods' JSON tables of them, and for a text table the same
  file in every language a mod has a copy of) are read for where each table ends; a table ends at the largest of
  those, and every waiting row is handed out from there in Mod priority order; the log says where each table's rows
  start. A table's cells may name a row of another file (a region's row names its place name's text), so all of them
  are numbered before any is merged. That read costs one pass over those files (the game's copy and each mod's) on the
  first data table open, and is not made when no row waits. From then on the number is recorded like any other:
  a mod turned on later that adds more rows there doesn't move it (its own rows move instead, as the merge's caveat
  says). The text tables of every language share the number.
- A name a mod that is on no longer declares (renamed, or taken out) gives its number back.
- The numbers are kept in `<profile>/mod-ids.txt`, one line per name: kind, table (rows), number, mod, name. When a
  kind runs out, or the file would pass 16384 records, the oldest names of mods that are off give theirs back. A line
  that doesn't read as a record (a hand edit, a damaged file), or holds a number outside its kind's range, is ignored,
  and the file as it was is kept as `mod-ids.txt.bad` before it is written again; a line of a kind a later build adds
  is kept as it is; a file that is there but can't be read is never written over.
- The log has a line for a name that got no number. The Mods tab lists, under the Mod priority list, each content
  mod's regions and how many numbers it was given, then the names that got none in orange (for the mods the game
  started with).

## Putting the numbers in

Before anything is compared, in each mod's copy of each data table:

- `@kind:name` cells and `"table"` names get their numbers;
- a region's `FLD_FieldNameList` row, a site's `FnetVeinList` row and every row a `mod.json` names are put at the row
  id they were given. Such a table grows, in the game's copy and in every mod's, by rows up to the highest id given; a
  row no enabled mod has is a copy of a placeholder (for `FLD_FieldNameList`, the game's unused region 20; for
  `FnetVeinList`, the game's unused site 47 with no location and the gap's own number; for locations and their menu
  rows, the game's unused camp slot `CAMP_1501_10`; else the table's last row) with
  a key of its own. Different mods' rows are then edits of different rows, and combine as such;
- a FrontierNav site of the game's that mods link their sites to (the game's links go both ways, so a mod puts its
  site in a free link column of the game site's row too): every mod's added links go into the free link columns, the
  game's links staying in theirs, higher priority first; a link that no longer fits (four per site) is left out with a
  line. Two mods linking to the same game site then both keep their links.

### What has no name

- **Spare game rows** (an unused site, location, vein or probe list row of the game's, a camp slot) that an older mod
  takes over instead of adding its own: they are not handed out. When two content mods edit the same such row, the
  lower one's edits to that row are left out whole, so no site is half one mod's and half the other's (a "left out"
  line). A mod that adds its sites (`sites` and `rows`, above) needs none.
- **Other values the game keeps one of per row** (an event flag of the game's own range, a site number): when rows two
  mods add share such a value in a column where every one of the game's rows has a value of its own, the lower mod
  gets a caveat line naming it.
- New rows a `mod.json` doesn't name are added at the end; when that gives them other row ids than in the
  mod's copy, the merge's caveat says so.

## Cost

- At start, and again only when the mods change (the mod loader's rebuild): each enabled mod's `mod.json` is read by
  the hand-out and by the mod state (one reader, two reads), and the records file is read, and written when a number
  was given. A few milliseconds.
- The rewrite runs inside the merge of a data table some content mod changes; a merge found in the cache (the numbers
  given are part of its key) costs nothing more.

## Limits

- Region ids are a byte: 24 to 255, less 80, 90 and 100, which the game's zone table keys story versions of its zones
  by (229 regions over all mods). The panels list as many as [regions.md](regions.md) says.
- FrontierNav sites: 34 over all mods (110 to 143). The game's FrontierNav keeps its sites in a fixed list of 144; a
  site row past it is not loaded, and a network link to one stops the game at start-up.
- A gap row (a number of a mod that is off) is a live copy of a game row with a key of its own: a table the game walks
  as a list (rather than by row id) sees it as one more entry, a copy of the one it was copied from. A hexagon gap is a
  copy of its region's last hexagon (the same cell and flags): it draws and opens with it, and the survey rate doesn't
  change. A row number far past a table's end means as many gap rows in every copy of it; past 1024 the merge report
  has a caveat line.
- Only data tables, the world raster's paint files and placement records take names. A script, a model, a map file or
  a whole placement file of a game zone (an added enemy in a spawn group) that holds such a number keeps it, and the
  check for numbers doesn't look in them.
- XCX Setup's Mods window doesn't make this check: it shows a mod left out for its numbers as on.
- A flag or row number in a column the check doesn't list is not noticed ("Only names for what a mod adds").
- A mod's region set is still numbered by its author: the set's number in `FLD_RegionSet@region:<name>` and its
  `gimmick/<number>/` folder are let through, and two mods that pick the same one share a set.
- A row gets no number, with a line, when no JSON table of the mods holds its table or its file could
  not be read. Ends are kept for at most 256 tables at once, and at most 64 files are read for them; past either, the
  rest get no number, with a line.
- A build from before names in place of numbers drops the records of these names (it reads such a `mod.json` entry as
  one it can't use). Back on this build they are handed out again, and a region or site may then
  get another number than before.
- One `mod.json` declares at most 4096 names, and the enabled mods' rows at most 252 tables; past either, the
  rest get no number, with a line. A row name is one name across tables (`@row:` names no table).
- The records file is per profile (per game folder). A save copied to another computer with another records file may
  meet other numbers for mods that were set up there in another order.
