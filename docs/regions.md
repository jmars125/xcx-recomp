# Map regions from mod data

The game knows its map regions by number: the five continents of Mira, New Los Angeles' districts and a few without
segments (Mira's region list, `FLD_FieldNameList`, has rows 0-23). Several places in the code list those regions by
hand: which ones have a segment (hexagon) table, which the Segments tab draws, which the survey panels show. So a game-
file mod could name a new region and paint it onto the world, but it would have no hexagons, no survey rate, no
rewards and no row in any panel.

With this feature data is enough. A region counts as a mod region when the game's data has a hexagon table for it,
`SEG_TerminalZone<id>` (for example `SEG_TerminalZone24`). Without such a table nothing changes: the game runs its own
code paths with its own data.

## Region ids

- **20 and 23**: rows of the game's region list without a hexagon table of their own. A mod can give one of them
  hexagons. Region 20 is also the Enemy Index's "Other" group (the story and add-on bosses), so naming row 20 renames
  that group in every enemy's info; prefer 23 or a far region. The code takes a `SEG_TerminalZone<id>` for any id below
  24 the game has no hexagon table for (0, 1, 8, 9, 11, 12 and 17-23), but only 20 and 23 have been tried; what
  hexagons on the others do is unknown.
- **24 to 255 ("far regions")**, apart from 80, 90 and 100, which the game's own field object rows use: ids past the
  game's list. Each gets a segment slot of its own past the game's 24, so every far region has its own hexagons, survey
  rate and survey rewards. The game's code treats a region past 24 as "not a field"; for a far region it counts as one,
  so its wrecks and enemies spawn. Collection points need a region set (below).

## What the game must find

This section lists what the game reads for a region, not how a mod delivers it: the code looks tables up by name and
reads rows by id in the data the game loaded, whatever put them there ([installer.md](installer.md) and
[bdat-merge.md](bdat-merge.md) cover how mods reach that data).

- **Region map**: the region's id on its cells in the world's region map, `zone/zone0001.atr`.
- **Region list rows**: a row for the region in `FLD_FieldNameList` (its name, a name condition, the field it lies in,
  and its discovery flag `flg`), and rows with its id in `MNU_ZoneNameConvert`, `FLD_WeatherRefer` and
  `FLD_ZoneEnvSe`. The region list is read by position (row = id - 1), so a far region needs the rows up to its id.
- **Map placement**: a `MNU_MapZoneInfo` row: where its name and label sit on the map, and the base of its hexagon grid.
- **Tables of the region's own**, found by name: `SEG_TerminalZone<id>` (its hexagons, in the layout of the game's
  `SEG_Terminal` tables, 128 rows at most: a region's slot holds 128 hexagons) and `MNU_SegMapInfoZone<id>` (its
  Segments tab markers).
- **Survey rewards**: rows in `SEG_ExploreReward` with the region's id. Their claimed marks are mod state: a
  `flag_index` of 0x8000 or more, named in the mod's `mod.json` ([mod-state.md](mod-state.md)).
- **Discovery flag**: a far region's is its `flg` (an integer column); a mod flag (0xC000 or more,
  [mod-state.md](mod-state.md)) is kept beside the save. A far region without one gets the mod flag 0xFE00 + id, never
  the game's own discovery flags (whose numbers, past the game's regions, belong to other flags). Ids 20 and 23 use the
  game's discovery flags 6168 and 6171.
- **Probe links** (optional, far regions only): `SEG_ProbeListZone<id>`, rows in the layout of `SEG_ProbeList`
  (integer columns: the site in column 3, up to 6 hexagon ids after it) that name a data probe site and hexagons of this
  region to uncover when a probe is installed there, after the game's own list for that site. A site that lies in one
  region can uncover hexagons of a neighboring far region this way.
- **Field objects** (optional): `FLD_RegionSet<id>` and the files it names, see "Region sets" below. Without it the
  region loads no collection points, treasure boxes, sounds or locations of its own.
- **Panel rows**: for the panels below, menu layouts with a row for each mod region (the game's layouts have exactly as
  many rows as it fills).

## Region sets

The game loads its field objects (collection points, treasure boxes and so on) per region: entering a region loads the
files its row in `gimmick/world_info.bin` names, and a collection point appears only in the region it was loaded for. A
far region has no row there (80, 90 and 100 do, which is why they are not for mods). A mod region names a set instead,
which the objects' loading and lookups use in place of any row of the game's, and a mod needs no copy of that file:

- **`FLD_RegionSet<id>`**: one row with the set's number in column 1 (an integer, 20000 to 59999; pick one no other mod
  uses). Regions that name the same number share the set, for example an island and the water around it: to the field
  objects they are one region.
- **The files**, in `gimmick/<number>/`, each optional: `arrangement_itempopdata.gimk` (collection points),
  `arrangement_tboxpopdata.gimk` (treasure boxes), `arrangement_sepopdata.gimk` (sounds) and
  `arrangement_locationdata.gimk` (locations). Their layout is the game's. They are looked for among the
  enabled mods' loose files; the log says so when a set has none.

A collection point's items come from the list its label names (`FLD_Litemlist<zone>`, with the zone beside the label),
so they don't depend on the region.

## What the game then does

- **Field objects**: entering the region loads its set, wherever the party comes from, and its collection points appear;
  the neighboring regions' go once the party is far enough from them (250 m on the continents, 400 m over the open
  sea), as at any other border.
- **Segments tab**: the region's hexagons and markers, with its name and survey rate. For ids 20 and 23 the minimap
  also outlines the current hexagon (not for a far region: see Limits).
- **Survey rate**: the region has its own rate, and Mira's total counts it like every other region with hexagons (the
  game's total is the plain mean of the regions' rates, so a small region weighs as much as a continent).
- **Survey Reward List**: a page per mod region with rewards, after the game's pages.
- **Region Intel** (hold ZL on the map; the Segments, Map and FrontierNav tabs) and **Map Shortcuts** (X on the map):
  a row or entry for each mod region, in id order (on the Segments tab before Mira's row), as many as the mod's layout
  has rows for.
- **Region Discovered** banner, wrecks, enemies, data probes and the survey reward pop-up work in the region as in the
  game's own. Wrecks and enemies a mod adds to a continent's own files are there while that continent's objects are
  loaded (see Limits).

## Setting

`region_tables` in `xcx.ini`, or `XCX_REGION_TABLES`: `1` (default) on, `0` off. Off, a mod's `SEG_TerminalZone<id>`
is not looked for and the game runs as without this feature. Read once a boot.

## How it works

The code generator (`recomp/regions.py`) adds hooks to the 2.0.0 build's main module, each site checked against the
instruction it expects when the code is generated; `runtime/regions.c` answers them. Which regions are the mods' own is
decided once a boot, when the game's data is loaded and the segment manager is made or the field objects get their first
region, whichever comes first: a table lookup by name for ids 0-23 without a game table and for every id 24-255. From
then on the hooks only read that decision; with no mod region every hook returns what the game had.

- The segment manager's init asks a fixed switch for each region's hexagon table; for a mod region the hook supplies
  `SEG_TerminalZone<id>`. The manager is allocated bigger when there are far regions, with one slot each after the
  game's 24, and its slot loops step over the manager's own fields to those slots. Where the code turns a region id
  into a slot, a far id becomes its slot; where it writes a slot number as a region, a far slot writes its id.
- The minimap's outline switch, the Segments tab's marker table and its layer lists (the continents, unrolled in the
  code) get the mod regions too.
- Survey panels: the Survey Reward List gets a row vector per far region past the panel's end and pages for them.
  Region Intel's lists and the Map Shortcuts list keep their row widgets in fixed arrays inside their panel; when mod
  regions exist the panel is allocated bigger and the lists' widget arrays move past its end, so the layout's extra
  rows get widgets.
- The field-region test (`region > 24` means "no field") answers 0 for a far region; the discovery flag of a far
  region comes from its `flg`; a probe install also uncovers the hexagons its site names in `SEG_ProbeListZone<id>`.
- Region sets: the game's table of region rows holds 32, 31 of them its own, and the loader has no bounds check. A mod
  region's row is kept outside the table (`runtime/region_sets.c`). The functions that load and free a set are given
  it, and so are the three calls that ask for the row of an object's region; the field's script, its effects and the
  region-wide sound a row can name, which read the same table, keep the game's answer (the sound objects of a set's
  `sepopdata` file are loaded). A region that shares a set counts as the set's first region wherever the field objects'
  code reads the current region.

## Cost

- No mod region: one table lookup per possible id (about 245) once a boot (see How it works), about 0.05 ms in all on a
  desktop CPU; every hook is a comparison that returns the game's value. With `region_tables = 0` not even the lookups
  run.
- With mod regions: the panels and the Segments tab do the game's own work for each extra region. The segment manager
  is 0x2510 bytes bigger per far region, plus one slot it skips (the 25th would overlap its own fields).
- Region sets: one more table lookup per mod region once a boot, 1620 bytes per set, and four checks for a mod's file
  once a boot and whenever a set is about to be loaded. A collection point's update makes one or two short calls into
  the runtime, with or without sets.

## Limits

- Only the 2.0.0 update's build gets the hooks.
- A mod that gives hexagons to id 20 or 23 uses the game's own discovery flag (6168 or 6171): entering the region sets
  it in the game's save itself, and it stays there after the mod is removed. That is harmless, as the game has no
  hexagons there.
- A set holds the four kinds of objects above. Enemies are not among them: they need tables of their own and memory the
  game sizes from its own rows.
- The game keeps two sets loaded: the region's and the last one before it. What a mod adds to a continent's own files
  inside its region is gone once that continent's set has been replaced; put it in the region's set.
- A mod region without a set (and without a row of the game's: 23 has an empty one) loads nothing and keeps the last
  two regions' objects loaded. Collection points among them don't appear there.
- Which regions are mod regions is decided once a boot: a mod with regions switched on or off while the game runs takes
  effect at the next start (as its data tables do).
- In a far region the minimap shows the land but no outline of the current hexagon; the Segments tab, the survey
  rate and the panels show the region's hexagons as for any other.
- What the panels show is capped by the mod's layouts and by the code, which grows each list to 16 rows: the Segments
  tab's region list holds 24 entries (the five continents and 19 mod regions); Region Intel on the Segments tab and on
  the Map tab has 16 rows (the game's 11 regions and Mira, so 4 mod regions), on the FrontierNav tab 16 (the game's 5,
  so 11 mod regions); Map Shortcuts 16 entries (the game's 8, so 8 mod regions). Mod regions go in id order; one past
  a cap, or past the rows its layout has, is left out of that panel, and the log says so once.
- The Enemy Index's "Region Found" filter has fixed checkboxes for the five continents and "Other"; enemies of a far
  region are listed under "Other".
- A region whose hexagons the game can't find (no `SEG_TerminalZone<id>`) is not a mod region, even if other tables
  name it.
