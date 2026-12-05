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
- **24 to 255 ("far regions")**: ids past the game's list. Each gets a segment slot of its own past the game's 24, so
  every far region has its own hexagons, survey rate and survey rewards. The game's code treats a region past 24 as
  "not a field"; for a far region it counts as one, so its wrecks, enemies and collection points spawn.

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
- **Panel rows**: for the panels below, menu layouts with a row for each mod region (the game's layouts have exactly as
  many rows as it fills).
- **Enemy Index** (optional): a `BTL_EnBookZone` row with the region's id as `ZoneID` gives the region a checkbox of its
  own in the filter's "Region Found" section; its enemies are those whose enemy row has that `ZoneID`.

## What the game then does

- **Segments tab**: the region's hexagons and markers, with its name and survey rate. For ids 20 and 23 the minimap
  also outlines the current hexagon (not for a far region: see Limits).
- **Survey rate**: the region has its own rate, and Mira's total counts it like every other region with hexagons (the
  game's total is the plain mean of the regions' rates, so a small region weighs as much as a continent).
- **Survey Reward List**: a page per mod region with rewards, after the game's pages.
- **Region Intel** (hold ZL on the map; the Segments, Map and FrontierNav tabs) and **Map Shortcuts** (X on the map):
  a row or entry for each mod region, in id order (on the Segments tab before Mira's row), as many as the mod's layout
  has rows for.
- **Enemy Index**: a region with a `BTL_EnBookZone` row gets a checkbox in the filter's "Region Found" section,
  labeled with its `FLD_FieldNameList` name (the name its enemies show as "Region Found" in their info), before
  "Other", in id order; "Other" no longer lists that region's enemies. The section scrolls, so there is no cap.
- **Region Discovered** banner, wrecks, enemies, data probes and the survey reward pop-up work in the region as in the
  game's own.

## Setting

`region_tables` in `xcx.ini`, or `XCX_REGION_TABLES`: `1` (default) on, `0` off. Off, a mod's `SEG_TerminalZone<id>`
is not looked for and the game runs as without this feature. Read once a boot.

## How it works

The code generator (`recomp/regions.py`) adds hooks to the 2.0.0 build's main module, each site checked against the
instruction it expects when the code is generated; `runtime/regions.c` answers them. Which regions are the mods' own
is decided once a boot, when the game's data is loaded and the segment manager is made: a table lookup by name for
ids 0-23 without a game table and for every id 24-255. From then on the hooks go by that decision; with no mod region
every hook returns what the game had, without a call into the game.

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
- The Enemy Index filter is built from a list of records in the game's data (a code, a kind and a label each). When
  the filter first opens, every `BTL_EnBookZone` row whose `ZoneID` is a mod region other than 0 or 20 adds a checkbox
  record before "Other" in a copy of that list, with a code of its own. The filter's matcher sends codes it doesn't know
  to its default case, where the hook matches the new codes against the enemy's `ZoneID`; where it tests
  "Other", a zone with its own checkbox counts as a continent; and the label setter shows the region's name for the new
  labels. The game keeps the checks by position, as it does for its own boxes; whether it writes them to the save has
  not been traced.
- The field-region test (`region > 24` means "no field") answers 0 for a far region; the discovery flag of a far
  region comes from its `flg`; a probe install also uncovers the hexagons its site names in `SEG_ProbeListZone<id>`.

## Cost

- No mod region: one table lookup per possible id (about 245) at the segment manager's creation, once a boot, about
  0.05 ms in all on a desktop CPU; every hook is a comparison that returns the game's value. With `region_tables = 0`
  not even the lookups run.
- With mod regions: the panels and the Segments tab do the game's own work for each extra region. The segment manager
  is 0x2510 bytes bigger per far region, plus one slot it skips (the 25th would overlap its own fields).
- Enemy Index, with mod regions: when the filter first opens, one table lookup and a cell read per `BTL_EnBookZone`
  row, once a boot; while the list is filtered, a checked mod region box costs one cell read per enemy, as the game's
  own region boxes.

## Limits

- Only the 2.0.0 update's build gets the hooks.
- A mod that gives hexagons to id 20 or 23 uses the game's own discovery flag (6168 or 6171): entering the region sets
  it in the game's save itself, and it stays there after the mod is removed. That is harmless, as the game has no
  hexagons there.
- Which regions are mod regions is decided once a boot: a mod with regions switched on or off while the game runs takes
  effect at the next start (as its data tables do).
- In a far region the minimap shows the land but no outline of the current hexagon; the Segments tab, the survey
  rate and the panels show the region's hexagons as for any other.
- What the panels show is capped by the mod's layouts and by the code, which grows each list to 16 rows: the Segments
  tab's region list holds 24 entries (the five continents and 19 mod regions); Region Intel on the Segments tab and on
  the Map tab has 16 rows (the game's 11 regions and Mira, so 4 mod regions), on the FrontierNav tab 16 (the game's 5,
  so 11 mod regions); Map Shortcuts 16 entries (the game's 8, so 8 mod regions). Mod regions go in id order; one past
  a cap, or past the rows its layout has, is left out of that panel, and the log says so once.
- Regions 0 and 20 get no Enemy Index checkbox: 0 most likely means "no zone", and the story and add-on bosses share
  20, so their enemies stay under "Other". Only a mod region gets one: a `BTL_EnBookZone` row for a zone without
  hexagons changes nothing.
- A region whose hexagons the game can't find (no `SEG_TerminalZone<id>`) is not a mod region, even if other tables
  name it.
