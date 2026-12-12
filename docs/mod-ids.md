# Numbers handed out to content mods

A content mod adds things the game finds by number: a map region (its id is a row of `FLD_FieldNameList` and a byte
of the world raster), a mod flag ([mod-state.md](mod-state.md)), a survey reward's claimed index, a FrontierNav site's
number, a new row of a table other tables point at by row id (a place name's text, a name condition, a landing spot,
a location, a probe list row). An author picks such numbers
by hand from the free ones, and two authors who never heard of each other pick the same ones. The data table merge
([bdat-merge.md](bdat-merge.md)) would then take their rows for the same rows and keep one: the second mod's region
loses its name, its rewards or its flags, or both mods share them.

So each mod names those things in its `mod.json`, with the number its own files use for each, and the recomp gives
every name a number no other enabled mod has. Before the data tables are merged, each mod's numbers are moved to the
ones it was given, wherever its tables hold them; the game only ever sees the given numbers.

## For mod authors

`mod.json` ([mod-state.md](mod-state.md) has the rest of the file):

```json
{
  "id": "ashen-shoal",
  "regions": [ { "name": "ashen-shoal", "id": 24 }, { "name": "ashen-reef", "id": 25 } ],
  "flags":   [ { "name": "discovered/ashen-reef", "type": 1 } ],
  "rewards": [ { "name": "ashen-reef/5" } ],
  "rows":    [ { "table": "FLD_NameCondition", "name": "cond/ashen-reef", "id": 23 },
               { "table": "<F05B0D47>", "name": "name/ashen-reef", "id": 617,
                 "refs": ["FLD_FieldNameList.name", "MNU_ZoneNameConvert.name"] },
               { "table": "<D12FB959>", "name": "loc/ashen-site", "id": 467 },
               { "table": "SEG_ProbeList", "name": "probe/ashen-site", "id": 107 } ],
  "sites":   [ { "name": "fn/ashen-site", "id": 110 } ]
}
```

- **Regions** (ids 24 to 255: past the game's 24 segment slots, ids 0 to 23, and within a byte of the world raster):
  `id`, which a region must have, is the region id the mod's own files use: its `FLD_FieldNameList` row, its
  region-named tables (`SEG_TerminalZone<id>` and the others below). Every author may write 24. A bare number
  (`"regions": [24, 25]`, also accepted) is a region named after its number (`#24`). A region under 24 (a row of the
  game's region list a mod takes over, [regions.md](regions.md)) is the mod's land as it is: never handed out or moved.
  Ids 80, 90 and 100 are never handed out: the game's zone table (`gimmick/world_info.bin`) keys story versions of its
  zones by them, so a region with one of those ids would load that version's placement files. A region whose own id is
  one of them moves. `"after"` or `"before"` (optional) places it in the map's lists next to a game region or another
  region ([regions.md](regions.md), "Placing a region in the lists").
- **Flags** (0xC000 to 0xFFFE) and **rewards** (0x8000 to 0xFFFF): `id` / `index` is optional. Without one, the name
  is used only through `@flag:` / `@reward:` cells (below). The hand-out gives flags from 0xC000 to 0xFDFF: 0xFE00 to
  0xFEFF are the mod regions' own discovery flags (0xFE00 + the region id, [regions.md](regions.md)).
- **Sites** (110 to 143): a FrontierNav site's number is its row of `FnetVeinList`, which the game's FrontierNav keeps
  144 of (its own sites are rows 0 to 109). `id`, which a site must have, is the row the mod's own copy adds the site
  at (110 to 255: a site added after the game's rows, not one of the game's unused rows taken over; it is moved to
  one of 110 to 143). Its location row,
  probe list row and hexagon are `rows` (below).
- A number outside its kind's range is left out with a line (moving it would rewrite the game's own values), and so is
  a second name with the same number in one mod (moving one of them would move every use of both).
- **Rows**: a row the mod adds to a table that other tables point at by row id (not `FLD_FieldNameList` or
  `FnetVeinList`, whose rows are `regions` and `sites`). `table` is the table's name or
  `<8 hex digits>` (its hash), `id` the row id it has in the mod's own copy (after the game's last row). `refs`
  lists further `Table.column` pairs that hold this row's id. Some tables' pointers are known and need no `refs`:
  `FLD_NameCondition` rows (from `FLD_FieldNameList.nameCondition`); location rows (`<D12FB959>`: a location's id is
  its row id; from its own id column, a site's location in `FnetVeinList`, map marks, hexagons' field location and
  Segments-tab markers in the hexagon and marker tables of every zone and mod region), whose row of the map's location menu (`<06FBB0CF>`) goes with it; and
  `SEG_ProbeList` rows (from a probe hexagon's segment id, in hexagons of type 1 only). A hexagon a probe reveals is
  a row of its region's hexagon table: name it with `refs` to the probe list's six reveal columns.
- Names: as in [mod-state.md](mod-state.md) (at most 95 bytes, no quote, backslash or control character), and no
  space at either end. A name is the mod's own: two mods may both have a region called `isle`.

In a JSON table ([bdat-merge.md](bdat-merge.md), "Tables as JSON", a table of only some rows included), an
integer cell may hold **`"@kind:name"`**
instead of a number (`"@region:ashen-reef"`, `"@flag:discovered/ashen-reef"`, `"@reward:ashen-reef/5"`,
`"@row:name/ashen-reef"`, `"@site:fn/ashen-site"`): the number that name was given. A JSON table may also say which table it is with a
**`"table"`** key, the name in which may end in a name of the same kind: `"table": "SEG_TerminalZone@region:ashen-reef"`
is the table `SEG_TerminalZone26` when Ashen Reef was given 26. A table named that way that the game doesn't have is a
new table of the mod ([bdat-merge.md](bdat-merge.md), "New tables"). A name the mod's `mod.json` doesn't declare leaves that table out, with a line.

### Labels of new locations

A location (a landmark, a viewpoint, an area name, a FrontierNav site's place) is tied together by a **label**: its
box in the zone's or set's `arrangement_locationdata` file has it, and its row of `FLD_Location` (`<D12FB959>`) has it
as text (`name`) and, as a hash, as the row's key (`ID`). All mods share those labels, of 16 characters at most, and
two authors can pick the same one. So a new location is named instead: declare its row in `mod.json`'s `rows`, and
say **`"@label:<that row's name>"`** wherever the label goes.

`mod.json`:

```json
"flags": [ { "name": "found/shore", "type": 1 } ],
"rows":  [ { "table": "FLD_Location", "name": "loc/shore", "id": 467 } ]
```

`romfs/bdat/common/FLD_Location.json` (its shown name `Loc_name`, its type `Loc_type` and
the other cells, as a game location's row has them, left out here):

```json
{ "patch": true, "rows": [
  { "ID": "@label:loc/shore", "name": "@label:loc/shore", "SkipTravel_id": "@row:loc/shore", "flg": "@flag:found/shore" }
] }
```

`romfs/gimmick/1501/arrangement_locationdata/<any name>.json`:

```json
{ "records": [
  { "label": "@label:loc/shore", "x": -6330, "y": 9.5, "z": 7832, "size": [12, 30, 0], "kind": 2, "type": 5 }
] }
```

- The label is made of the mod's id and the name, nothing else: the same on every computer and at every start, so
  nothing records it. It is `L_` and the 64-bit FNV-1a hash of `<mod id>/<name>` in 13 base 32 digits (A-Z, 2-7, the
  highest first): 15 characters, as no label of the game's uses the last of its 16 bytes. `loc/shore` of `ashen-shoal`
  is `L_IKSE2OCFRUBYH`. The log says each one at start.
- Two mods may both have a `loc/shore`. Saves don't hold labels (that a location was found is the flag its `flg`
  names), so a location given another name stays found as long as the flag keeps its own.
- The game finds a location's row by the label's 32-bit hash, so two labels can meet there, rarely (one name in about
  9 million has the key of a game location). Of two mods' named locations with one key the lower mod's is refused, in its
  rows and its boxes; one with the key of a row the table has (a game location's) is refused in the rows, and one with
  the key of a label its location file has in the boxes. Each has a line in the log and the Mods tab: give the
  location another name. A refused name leaves out all of the mod's `FLD_Location.json`, and of its boxes the JSON file
  that says it (or, for a key the location file has, all its records for that file); boxes it has elsewhere stay and
  find nothing, or with a game location's key that location, until the name is changed.
- A location's `ID` and `name` are the same `@label:`.
- `@label:` goes in those two places alone. Anywhere else (a table given whole, another table's text or hash cell, a
  record in a file other than `arrangement_locationdata`) the file is left out with the reason. Nothing else of the
  game's holds a location's label: the map, fast travel, hexagons and FrontierNav find a location by its row id
  (`@row:`). Labels of other things (NPCs, collection points, treasure boxes, sounds and the rest) are
  written as they are: an NPC's begins with the look it has, and the others' belong to other tables.
- A landmark also needs its row of the map's location menu (`FLD_SkipTravel`, at the same row id) and, for fast travel, a
  landing spot (`FLD_FormationList`) that row names; its icon and name on the map screen are a row of `<1035774A>`
  with the location's id.
- A game location's label stays as the game has it, and a label written by hand for a new location still works.

## How numbers are given

- A name keeps the number it was given at an earlier start for as long as no other mod holds it, also while its mod
  is off. So the numbers stay the same from one start to the next, a save made with a mod finds its regions where they
  were, and adding a new mod never moves another mod's numbers. One exception: a region's own number (the one its
  mod's files use) held by a mod that is off goes to the mod that is on, since files other than data tables and the world
  raster (the zone table, placement files) keep a mod's own region ids; the mod that is off moves when it comes back.
- Then every name whose own number is free keeps it, and the rest get the first free number of their kind. Both go in
  Mod priority order among names new to the records: of two mods that picked the same numbers, the lower one moves. A
  name already recorded keeps its number whatever the priority, so a mod turned on later than another moves even when
  it sits above it.
- A row's number is looked for from the row id its mod's own copy uses, upward; a number among the game's own rows is
  refused by the merge, which moves nothing for it.
- A name a mod that is on no longer declares (renamed, or taken out) gives its number back.
- The numbers are kept in `<profile>/mod-ids.txt`, one line per name: kind, table (rows), number, mod, name. When a
  kind runs out, or the file would pass 16384 records, the oldest names of mods that are off give theirs back. A line
  that doesn't read as a record (a hand edit, a damaged file), or holds a number outside its kind's range, is ignored,
  and the file as it was is kept as `mod-ids.txt.bad` before it is written again; a line of a kind a later build adds
  is kept as it is; a file that is there but can't be read is never written over.
- The log has a line for every number moved from the one its mod's files use, and for a name that got none. The Mods
  tab lists, under the Mod priority list, each content mod's regions and how many numbers it was given and moved,
  then the moved ones in yellow and the names that got none in orange (for the mods the game started with).

## Moving a number

Before anything is compared, in each mod's copy of each data table:

- `@kind:name` cells and `"table"` names get their numbers;
- the mod's own (local) numbers get the given ones, in the cells known to hold that kind, and only where the mod's
  copy differs from the game's (the game's own values are never touched):
  - regions: columns named `zone` or `ZoneID` in any table, and the region columns of `FLD_WeatherRefer`,
    `MNU_ZoneNameConvert`, `MNU_MapZoneInfo`, the location menu rows, `ITM_CollectList` and `collepediareward`; the
    region-named new tables
    (`SEG_TerminalZone<id>`, `MNU_SegMapInfoZone<id>`, `SEG_ProbeListZone<id>`, `FLD_RegionSet<id>`) are renamed with
    the region;
  - flags: every 16- or 32-bit unsigned cell;
  - rewards: `SEG_ExploreReward`'s claimed index;
  - sites: `FnetVeinList`'s site number and its four network links, a location's site number (F_spot), and a probe
    list row's site in `SEG_ProbeList` and the `SEG_ProbeListZone<id>` tables;
  - rows: the columns the `refs` and the known pairs name;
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

A number of a kind not listed, or in a column the list doesn't name, keeps its old value: a JSON name cell is always
exact, a local number only where the census knows the column.

### What can't be moved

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
  given are part of its key) costs nothing more. A single mod's table is merged only when one of its numbers moved.

## Limits

- Region ids are a byte: 24 to 255, less 80, 90 and 100, which the game's zone table keys story versions of its zones
  by (229 regions over all mods). The panels list as many as [regions.md](regions.md) says.
- A region set's number (`FLD_RegionSet<id>`, the `gimmick/<number>/` folder, [regions.md](regions.md)) is not handed
  out: it is the mod's own pick, and two mods that pick the same one share a set.
- FrontierNav sites: 34 over all mods (110 to 143). The game's FrontierNav keeps its sites in a fixed list of 144; a
  site row past it is not loaded, and a network link to one stops the game at start-up.
- Moving a local number is only as good as the census of where such numbers live; a mod that keeps a region id or a
  flag id somewhere else (a column not listed, a script, a file other than a data table) keeps its old number
  there. Names in JSON tables avoid that.
- A flag's own number is moved in every 16- or 32-bit unsigned cell the mod changed: a cell of another kind that happens
  to hold the same number (0xC000 and up) moves too. `@flag:` names in JSON tables are exact.
- A gap row (a number of a mod that is off) is a live copy of a game row with a key of its own: a table the game walks
  as a list (rather than by row id) sees it as one more entry, a copy of the one it was copied from. A hexagon gap is a
  copy of its region's last hexagon (the same cell and flags): it draws and opens with it, and the survey rate doesn't
  change. A row number far past a table's end means as many gap rows in every copy of it; past 1024 the merge report
  has a caveat line.
- When a moved mod's table can't be served moved (the merge fails), the game reads that mod's own numbers there while
  the mod state uses the numbers given; the log says so.
- Only data tables and the world raster are rewritten. The raster `zone/zone0001.atr`, whose cells hold region ids, is
  painted with the numbers given: a mod's paint files and whole copy name its regions by name or by their own numbers
  ([region-paint.md](region-paint.md)). Other files that hold these numbers, as a whole copy or a file patch (`.xpatch`,
  [file-patches.md](file-patches.md)), are used as the mod has them (the zone table `gimmick/world_info.bin`; map
  files, whole or as pieces; a patch of the raster): a moved region keeps its old id there, and two mods with the same
  such file still clash by priority. A zone's placement files are combined label by label
  ([placement-files.md](placement-files.md)), the numbers in a whole copy kept as they are (a patch of a placement file
  that is not combined is used as it is, its numbers too); a spawn group written as JSON names a mod's enemy row as
  `"@row:<name>"`.
- One `mod.json` declares at most 4096 names, and the enabled mods' rows at most 252 tables; past either, the
  rest get no number, with a line. A row name is one name across tables (`@row:` names no table).
- The records file is per profile (per game folder). A save copied to another computer with another records file may
  meet other numbers for mods that were set up there in another order.
