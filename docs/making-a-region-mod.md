# Making a region mod

A region mod adds a map region of its own to Mira: land, its name on the map and in the region banner, hexagons with a
survey rate and rewards, rows in the map's panels, collection points, an Enemy Index checkbox and its picture on the
minimap. It ships none of the game's files: only data rows, tables and files of its own, which the game combines with
its own copies and with every other enabled region mod while it runs.

This guide makes one such mod from start to finish, **Ashen Shoal**: a small island on the open sea west of Primordia,
region 24. Each step shows the file the mod ships, or the tool command that writes it with the tool's own output, and
links the reference doc for the details. All of it is the mod's own: its names, its numbers, its text and its land.

The table lists every step:

| Step | The mod ships | Reference | In |
|---|---|---|---|
| [1. The mod's folder](#1-the-mods-folder) | `mod.json` | [mod-ids.md](mod-ids.md), [mod-state.md](mod-state.md) | master |
| [2. The region's rows](#2-the-regions-rows) | data rows as JSON | [regions.md](regions.md), [bdat-merge.md](bdat-merge.md) | master |
| [3. Hexagons and survey rewards](#3-hexagons-and-survey-rewards) | new tables, reward rows | [regions.md](regions.md) | master |
| [4. Its cells on the region map](#4-its-cells-on-the-region-map) | a paint file (or a file patch) | [region-paint.md](region-paint.md), [file-patches.md](file-patches.md) | master |
| [5. The land](#5-the-land) | map pieces | [map-mods.md](map-mods.md) | master |
| [6. Collection points](#6-collection-points) | a region set | [regions.md](regions.md), [placement-files.md](placement-files.md) | master |
| [7. Enemy Index](#7-enemy-index) | one data row | [regions.md](regions.md) | master |
| [8. The minimap](#8-the-minimap) | minimap tiles | [regions.md](regions.md) | master |
| [9. Where it sits in the lists](#9-where-it-sits-in-the-lists) | `after` in `mod.json` | [regions.md](regions.md) | master |
| [10. Install and check](#10-install-and-check) | a `mods/<id>/` folder | [installer.md](installer.md) | master |

## What you need

- A recomp build of the game's 2.0.0 update (the region hooks exist only there) and an installed game for testing.
- Python 3 for the tools in `tools/` (`python` below; `py` on Windows).
- The game's own copies of the files you compare against, side by side in one folder of your work area (`game/` below,
  no subfolders): the map files `ma9990.wismhd`, `.wismda`, `.winvhe` and `.winvda` (from `map/`), the collision files
  your map tool changed, `<name>.wihkar` (from `map/mapcoli/`), and, for a build without paint files, `zone0001.atr`
  (from `zone/`). Unpack them from the game's archive (`sts.arh` / `sts.ard`) with an archive tool for the game. The
  tools read them to find what you changed; none of their bytes go into the mod.
- Your own map editor's output for the land (`edits/` below): an edited copy of the map header and of its data file with
  the new chunks appended (or a folder of just those chunks), and edited collision files. See step 5.

The commands below run from the work folder, with the recomp checkout's `tools/` beside it; the mod is `ashen-shoal/` in
the same folder.

## 1. The mod's folder

`ashen-shoal/mod.json` names everything the mod numbers: its region, its mod flags, its survey rewards' claimed marks
and the rows it adds to tables that other tables point at by row id.

```json
{
  "id": "ashen-shoal",
  "version": "1",
  "regions": [
    {"name": "ashen-shoal", "id": 24, "after": "primordia", "set": "ashen"}
  ],
  "flags": [
    {"name": "discovered/ashen-shoal", "type": 1},
    {"name": "hex/1/open", "type": 1},
    {"name": "hex/1/active", "type": 1}
  ],
  "rewards": [
    {"name": "ashen-shoal/30"},
    {"name": "ashen-shoal/60"},
    {"name": "ashen-shoal/100"}
  ],
  "rows": [
    {"table": "FLD_NameCondition", "name": "cond/ashen-shoal", "id": 22},
    {"table": "<F05B0D47>", "name": "name/ashen-shoal", "id": 616, "refs": ["FLD_FieldNameList.name", "MNU_ZoneNameConvert.name"]}
  ]
}
```

- **The region** is 24, the first far region (ids 24 to 255, [regions.md](regions.md), "Region ids"). Every region mod
  may write 24: when another enabled mod has picked it too, the recomp gives one of them another number and rewrites
  that mod's tables ([mod-ids.md](mod-ids.md)). So every file below names the region as `@region:ashen-shoal`, never as
  24, except the region list's own row, which `id` places.
- **Flags and rewards** have no numbers here: the tables below name them as `@flag:` and `@reward:`, and the recomp
  hands them out from the mods' ranges. Their state (a found region, a claimed reward) is kept beside the save, not in
  it ([mod-state.md](mod-state.md)).
- **Rows**: the name condition and the place name are new rows of tables that other tables point at by row id. `id` is
  the row the mod's own copy gives each (the row after the game's last); the recomp moves them when another mod adds
  rows there too, and fixes the cells `refs` names.
- `after` is step 9.

## 2. The region's rows

Each table the mod changes is a JSON file of only the rows it adds, `"patch": true`, under `romfs/bdat/common/` (or
`romfs/bdat/<language>/common_ms/` for text). The game merges them into its data at start-up
([bdat-merge.md](bdat-merge.md), "Tables of only some rows"). A column is named by its plain name where that is known,
else by the game's hash of it, `<8 hex digits>`; a hash cell (a row's `ID` key) may hold any name, which hashes to a key
of the mod's own.

**The region list**, `FLD_FieldNameList.json`. Its row is the region's: the field it lies in (Primordia's, `zoneNo`
1501, with that field's map, script and sound settings in the other cells), its name, the condition for showing it, and
its discovery flag `flg`, which the game sets when the party first enters.

```json
{
  "patch": true,
  "rows": [
    {"ID": "ashen_shoal", "name": "@row:name/ashen-shoal", "nameCondition": "@row:cond/ashen-shoal", "zoneNo": 1501, "<624D37A7>": "1501", "map": "ma9990", "<4254AA95>": 1, "flg": "@flag:discovered/ashen-shoal", "<0183F0E1>": "cf/ma/ma02", "<00DC74F8>": "cf/map/se_zone1501", "<206A03FE>": 2, "<7F563705>": 1, "script": "fld_1501.sb", "<8A3E66B7>": 3, "<8B7D0C04>": 5, "<D877D87F>": 33, "<A34E7F21>": 20, "<2CC4F780>": 10, "<43774B66>": 100, "<875DEEE6>": 20, "<A9CD7C1F>": 10, "<DABBBDEC>": 100}
  ]
}
```

**The name and when it shows**: `FLD_NameCondition.json` (always, naming the name row) and the text itself,
`bdat/us/common_ms/F05B0D47.json` (the place names). The text tables are per language: `us` is English, and a mod
ships the same file, translated, in each language folder of `bdat/` (`jp`, `fr`, `ge`, `it`, `sp`, `kr`, `cn`, `tw`). A
language it leaves out shows the English name ([bdat-merge.md](bdat-merge.md), "Text in every language").

```json
{
  "patch": true,
  "rows": [
    {"ID": "ashen_shoal_cond", "<B5FBED01>": "@row:name/ashen-shoal", "<3D6B02F6>": 1, "<798D018C>": "@row:name/ashen-shoal"}
  ]
}
```

```json
{
  "patch": true,
  "rows": [
    {"<8C7DD24D>": "ashen_shoal_name", "<554EE944>": 18, "name": "Ashen Shoal"}
  ]
}
```

**The tables the game searches by region**: the map's region names (`MNU_ZoneNameConvert.json`), the weather
(`FLD_WeatherRefer.json`: Primordia's, region 2), the ambient sound (`FLD_ZoneEnvSe.json`: a row with no sounds of its
own) and the map placement (`MNU_MapZoneInfo.json`: where the region's label and name sit, and the base of its hexagon
grid).

```json
{
  "patch": true,
  "rows": [
    {"ID": "ashen_shoal_zone", "<8C44DF98>": "@region:ashen-shoal", "name": "@row:name/ashen-shoal", "<AAB795A6>": 2}
  ]
}
```

```json
{
  "patch": true,
  "rows": [
    {"ID": "ashen_shoal_weather", "<8C44DF98>": "@region:ashen-shoal", "<D4A59A9D>": 2}
  ]
}
```

```json
{
  "patch": true,
  "rows": [
    {"ID": "ashen_shoal_env", "ZoneID": "@region:ashen-shoal"}
  ]
}
```

```json
{
  "patch": true,
  "rows": [
    {"ID": "ashen_shoal_map", "zone_id": "@region:ashen-shoal", "<3ADFAA3B>": -6330.0, "<401C54D5>": 7830.0, "<C5FB37C0>": -5225.0, "<6D72234B>": 3078.0, "<0451C2BA>": 1, "<826F32AB>": 1, "<B4083587>": -6330.0, "<1B0FAB30>": 7740.0}
  ]
}
```

What each table is for, and what the game does with the region once it finds them: [regions.md](regions.md), "What the
game must find" and "What the game then does".

## 3. Hexagons and survey rewards

A region is a mod region when the game's data has a hexagon table for it, `SEG_TerminalZone<id>`. It is a new table, so
it is whole: its columns (`schema`, the layout of the game's `SEG_Terminal` tables) and its rows. Its `"table"` key
names it with the region's name, so it becomes `SEG_TerminalZone24`, or whatever number the region was given
([bdat-merge.md](bdat-merge.md), "New tables"). Its file name must not be the name of a table the game has: Ashen
Shoal's is `SEG_TerminalZone-ashen-shoal.json`. It has one hexagon, at cell (-3, 9) of the grid whose base
`MNU_MapZoneInfo` gives, opened and activated by two of the mod's flags:

```json
{
  "table": "SEG_TerminalZone@region:ashen-shoal",
  "schema": [
    {"name": "ID", "type": 9},
    {"name": "<82E1292F>", "type": 4},
    {"name": "<66A25620>", "type": 4},
    {"name": "<11CD08CD>", "type": 2},
    {"name": "<5BF33ED8>", "type": 1},
    {"name": "<70BAC821>", "type": 2},
    {"name": "<018D2A75>", "type": 2},
    {"name": "<7FB034E7>", "type": 1},
    {"name": "<CE1D0217>", "type": 1},
    {"name": "<174DFD51>", "type": 1},
    {"name": "<6F650425>", "type": 2}
  ],
  "rows": [
    {"$id": 1, "ID": "ashen_hex_1", "<82E1292F>": -3, "<66A25620>": 9, "<11CD08CD>": "@flag:hex/1/open", "<5BF33ED8>": 1, "<70BAC821>": 7, "<018D2A75>": 0, "<7FB034E7>": 60, "<CE1D0217>": 60, "<174DFD51>": 63, "<6F650425>": "@flag:hex/1/active"}
  ]
}
```

A region holds at most 128 hexagons. Its markers on the Segments tab are another new table of its own,
`MNU_SegMapInfoZone<id>`, and probe links into a neighbor's site `SEG_ProbeListZone<id>` (both optional;
[regions.md](regions.md)).

**Survey rewards**, `SEG_ExploreReward.json`: rows with the region's id, here credits at 30, 60 and 100 percent. Each
names its claimed mark as one of the mod's rewards, so the mark is kept in the mod state.

```json
{
  "patch": true,
  "rows": [
    {"ID": "ashen_reward_30", "zone": "@region:ashen-shoal", "<9B731D66>": 30, "<C198C386>": 1, "<9E390E27>": 0, "<C863AF0C>": 0, "<A6B38080>": 50000, "<91C93FAD>": "@reward:ashen-shoal/30"},
    {"ID": "ashen_reward_60", "zone": "@region:ashen-shoal", "<9B731D66>": 60, "<C198C386>": 1, "<9E390E27>": 0, "<C863AF0C>": 0, "<A6B38080>": 100000, "<91C93FAD>": "@reward:ashen-shoal/60"},
    {"ID": "ashen_reward_100", "zone": "@region:ashen-shoal", "<9B731D66>": 100, "<C198C386>": 1, "<9E390E27>": 0, "<C863AF0C>": 0, "<A6B38080>": 200000, "<91C93FAD>": "@reward:ashen-shoal/100"}
  ]
}
```

With these the region has its own survey rate, counted in Mira's, a page in the Survey Reward List and a row in Region
Intel and Map Shortcuts. The panels need nothing of the mod's: the recomp adds their rows from the game's own layouts.

## 4. Its cells on the region map

The world's region map, `zone/zone0001.atr`, says which region each 10 m cell of Mira belongs to. The region banner, the
map's header and the survey read it, so the island's cells must say region 24.

A **paint file** lists only the mod's cells, as runs, and the game paints every enabled
mod's paint onto its own map. `tools/region_paint.py` writes one from a polygon of world X,Z points (or from a mask
image). It writes into an existing folder, so make that first (`mkdir -p` in a Unix shell,
`New-Item -ItemType Directory -Force` in PowerShell):

```
$ mkdir -p ashen-shoal/romfs/zone/zone0001
$ python tools/region_paint.py polygon ashen-shoal/romfs/zone/zone0001/ashen.json --region @region:ashen-shoal --points "-6500,7700 -6100,7700 -6100,8050 -6500,8050"
1400 cell(s) painted @region:ashen-shoal
ashen-shoal/romfs/zone/zone0001/ashen.json: 35 run(s), 1400 cell(s)
$ python tools/region_paint.py info ashen-shoal/romfs/zone/zone0001/ashen.json
1400 cell(s)
  region @region:ashen-shoal: 1400 cell(s), ~0.14 km2
  world x -6495..-6105, z 7705..8045 (cell centers)
```

The file holds runs of `[row, col, len, region]`, the region by its name, so it follows the number the region was given.
How mods combine, the cell rule and the report: [region-paint.md](region-paint.md).

**On a build without paint files** (releases before them), the mod ships the same cells as a file patch of the game's
map: paint a copy of `zone/zone0001.atr` with the region's own number (24) in your own tool, then let
`tools/file_patch.py` keep only your bytes ([file-patches.md](file-patches.md)):

```
$ python tools/file_patch.py make game/zone0001.atr edits/zone0001.atr ashen-shoal/romfs/zone/zone0001.atr.xpatch
ashen-shoal/romfs/zone/zone0001.atr.xpatch: 7448 bytes (1400 of them the mod's own, the rest offsets into the game's copy)
$ python tools/file_patch.py check game/zone0001.atr ashen-shoal/romfs/zone/zone0001.atr.xpatch
applies; the longest run of added bytes the game's copy has: 0 (must be under 8)
```

A patch holds the region's own number, which is not moved when the region is given another one, and only the top mod's
patch of a file is used, so two region mods with patches don't combine. A build with paint files uses a patch only while
no mod has a paint file. Ship the paint file; add the patch for older builds if you need them.

## 5. The land

New ground is entries of the world map's tables and the chunks they point at, collision bodies, and navmesh tiles for
enemies. A mod ships them as **map pieces**, `romfs/map/ma9990.pieces/`, which the game puts together with its own map
at start-up, with every other map mod's pieces ([map-mods.md](map-mods.md)).

The recomp has no editor for the land itself: the terrain and props, the navmesh tiles and the collision are made with
your own tools, as an edited copy of the map header and of its data file with the new chunks appended past the game's
data (or a folder of just those chunks), and edited collision files. `tools/map_pieces.py make` turns that into
pieces, and `verify` builds the map the way the game will and checks it against your edit. Each collision file your
land touches is one `--coli`:

```
$ python tools/map_pieces.py make ashen-shoal/romfs/map/ma9990.pieces --game game --map edits/ma9990.wismhd edits/map-chunks --nav edits/ma9990.winvhe edits/nav-chunks --coli edits/ma00a_grd.wihkar --coli edits/ma02a_grd.wihkar
mapcoli/ma00a_grd provenance: 1 of 1 added bodies and 1 of 1 mesh headers written from fields; 0 other shapes; 0 game bodies changed
mapcoli/ma00a_grd: 1 bodies added, 0 game bodies changed, 5632 items, 2 pointer fields, 428816 bytes of shapes
mapcoli/ma02a_grd provenance: 1 of 1 added bodies and 1 of 1 mesh headers written from fields; 0 other shapes; 0 game bodies changed
mapcoli/ma02a_grd: 1 bodies added, 0 game bodies changed, 5632 items, 2 pointer fields, 428816 bytes of shapes
ashen-shoal/romfs/map/ma9990.pieces: 44 lines, 22 files, 6205472 bytes of pieces
$ python tools/map_pieces.py verify ashen-shoal/romfs/map/ma9990.pieces --game game --map edits/ma9990.wismhd edits/map-chunks --nav edits/ma9990.winvhe edits/nav-chunks --coli edits/ma00a_grd.wihkar --coli edits/ma02a_grd.wihkar
wismhd: built 474487 bytes, xxh64 52989958a7943dbc; data 962550016 + 2103320 bytes in 4 pieces
winvhe: built 1719744 bytes, xxh64 3947ceddaa31c693; data 141927488 + 3063808 bytes in 16 pieces
mapcoli/ma00a_grd: built 679936 bytes, xxh64 3656a881faec6b68; 1 bodies added, 0 changed
mapcoli/ma02a_grd: built 14641152 bytes, xxh64 556004d0ee3a051c; 1 bodies added, 0 changed
ok: every entry and every piece matches the edited map
```

The island's collision is one body in each of the two collision files its ground lies in. `pieces.txt` names the game
copies the pieces were made against (`made-from`), then the entries the mod changes and the files it brings:

```
xcx-map-pieces 1
# made by tools/map_pieces.py
made-from wismhd 474487 ea4b8f342e148e5c
chunk wismhd terrain 1 52 terrain-1-52.xbc1 8024064
set wismhd terrain 1 12 u32 3318550528
...
made-from winvhe 1719744 cd1db91dcb7cae0f
chunk winvhe tile 925 4 tile-925-4.bin 2048
...
made-from mapcoli/ma00a_grd 182272 1ae1cffdbdf88842
bodies mapcoli/ma00a_grd bodies-ma00a_grd.bin 519172
made-from mapcoli/ma02a_grd 14145536 e02605e8884778cb
bodies mapcoli/ma02a_grd bodies-ma02a_grd.bin 519172
```

Pieces hold no region ids: the island is region 24 because of its cells (step 4), so the numbers the recomp hands out
leave the pieces alone.

A build that doesn't know a line of the mod's `pieces.txt` leaves out all of that mod's pieces, not just the line: a
`grow` line or a version 3 bodies file (`make` writes one when the mod changes a game body) needs a build that
knows it. Ashen Shoal has neither.

**Collision from fields.** `tools/havok_mesh.py` and `tools/havok_tag.py` write collision bodies and mesh
shapes from your triangles, field by field, so new ground carries nothing of a game record; `make` prints a provenance
line per collision file, and `provenance` checks a finished pieces folder:

```
$ python tools/map_pieces.py provenance ashen-shoal/romfs/map/ma9990.pieces --game game
mapcoli/ma00a_grd provenance: 1 of 1 added bodies and 1 of 1 mesh headers written from fields; 0 other shapes; 0 game bodies changed
mapcoli/ma02a_grd provenance: 1 of 1 added bodies and 1 of 1 mesh headers written from fields; 0 other shapes; 0 game bodies changed
ok: 2 bodies file(s), every added body and mesh header written from fields
```

**The navmesh grid.** Enemies find their way, and a map jump finishes loading, only where the navmesh grid has
cells: it covers about 12 km from Mira's center. Land past that to the east or south grows the grid with a
`grow winvhe grid 0` line, which `make --nav` writes when your edited header's grid is bigger. Ashen Shoal lies inside
the game's grid and needs none.

## 6. Collection points

Field objects (collection points, treasure boxes, sounds, locations) load per region. A far region gets them from a
**region set** of its own ([regions.md](regions.md), "Region sets"). Its entry in `mod.json` names the set (step 1:
`"set": "ashen"`), and the set's files are in `romfs/gimmick/@ashen/`. The recomp gives the set a number no other mod has
and serves the files under it; another mod may call its set `ashen` too.

Ashen Shoal's set holds five collection points. The game has no file for a set, so the mod ships only its records, as
JSON in a folder named after the file, `romfs/gimmick/@ashen/arrangement_itempopdata/points.json`. The recomp puts them
on an empty file of that kind ([placement-files.md](placement-files.md), "An empty base"):

```json
{
  "records": [
    {"label": "LI_A001", "zone": 1501, "x": -6330, "y": 9.5, "z": 7832, "size": [1, 0.1, 0], "kind": 1, "type": 4},
    {"label": "LI_A002", "zone": 1501, "x": -6298, "y": 51.2, "z": 7952, "size": [1, 0.1, 0], "kind": 1, "type": 4},
    {"label": "LI_A003", "zone": 1501, "x": -6242, "y": 38.1, "z": 7880, "size": [1, 0.1, 0], "kind": 1, "type": 4},
    {"label": "LI_A004", "zone": 1501, "x": -6290, "y": 40.6, "z": 7896, "size": [1, 0.1, 0], "kind": 1, "type": 4},
    {"label": "LI_A005", "zone": 1501, "x": -6346, "y": 2.6, "z": 7816, "size": [1, 0.1, 0], "kind": 1, "type": 4}
  ]
}
```

An empty file has no record to copy, so each record gives everything: its place, its three sizes (the first is the
radius its item appears in, here 1 m), and the `kind` and `type` of a collection point (1 and 4). A record without one
of them is refused, and with it every record the mod has for that file, with the reason in the log and the Mods tab.

What a point gives is the row of an item list with its label's name: here `LI_A001` to `LI_A005`, rows of Primordia's
list, `Litemlist1501`, which `zone` names.

For items of its own choice a mod leaves `zone` out, gives its points labels of its own, and adds a list for the set: a
new table in `romfs/bdat/common/` (`Litemlist-ashen.json`, say). Like the hexagon table of step 3 it is whole, with no
`"patch"`: the `schema` is the columns of `Litemlist1501` in their order, and `rows` has a row per label, every column
in each, their `$id`s counting up from 1. The easiest start is a row of `Litemlist1501` with the label and the items
changed (shortened here to the columns a mod changes):

```json
{
  "table": "Litemlist@set:ashen",
  "schema": [ {"name": "<DBEA0DF4>", "type": 9}, {"name": "<DBAF43F0>", "type": 7} ],
  "rows": [
    {"$id": 1, "<DBEA0DF4>": "shoal_pt1", "<DBAF43F0>": "shoal_pt1", "<44F6C2ED>": 27, "<85B80623>": 11, "<225DAE4E>": 25},
    {"$id": 2, "<DBEA0DF4>": "shoal_pt2", "<DBAF43F0>": "shoal_pt2", "<44F6C2ED>": 27, "<85B80623>": 12, "<225DAE4E>": 25}
  ]
}
```

The first two columns both hold the label. Then come eight choices of three columns each, of which a pickup gives one:
what kind of item (27: a collectible), its row in that kind's table (`ITM_CollectList`) and its weight (the game's add
up to 100).

The same JSON adds records to a placement file the game has: the recomp combines them with the game's copy and every
other mod's (two mods adding collection points to Primordia both keep theirs), including enemy spawn groups in a
continent's spawn file.

**Collectibles of its own** get a Collectopedia page for the region, after the five continents
([regions.md](regions.md), "Collectopedia"): rows of `ITM_CollectList` with `"<8C44DF98>": "@region:ashen-shoal"` (its
`zoneID`), at least one and at most 8 in each of the ten categories, their lucky panel, row and region rewards as
`collepediareward` rows with the same `zoneID`, each row named in `mod.json`'s `rows` ([mod-state.md](mod-state.md),
"Collectibles"). A collection point gives one when its `Litemlist` row names it as `"@row:<name>"`. Pictures
(a banner for the page, one per collectible) are DDS files beside the RomFS folder ([collectopedia-pictures.md](collectopedia-pictures.md)).

## 7. Enemy Index

A `BTL_EnBookZone` row with the region's id (`BTL_EnBookZone.json`) gives the region a checkbox in the Enemy Index
filter's "Region Found" section, labeled with its name; it lists the enemies whose enemy row has that `ZoneID`.

```json
{
  "patch": true,
  "rows": [
    {"ID": "ashen_shoal_book", "ZoneID": "@region:ashen-shoal"}
  ]
}
```

## 8. The minimap

The field minimap draws 256 x 256 pixel tiles of 2 m. A mod ships its own, outside its
RomFS, as `<mod>/minimap/<col>_<row>.dds` (the folder's name in lowercase), where the tile under (x, z) is column
`floor((x + 9984) / 512)`, row `floor((z + 9984) / 512)`: 256 x 256 BC7 DDS files with all 9 mips. Ashen Shoal's island
touches four tiles, `minimap/6_34.dds`, `6_35.dds`, `7_34.dds` and `7_35.dds` (87,556 bytes each), drawn in the game's
minimap color (16, 88, 120) as a faint fill with a stronger coastline and encoded with a BC7 encoder of your choice. A
tile over a cell the game has replaces the game's picture there. Rules and limits: [regions.md](regions.md), "The
minimap's picture". The map screen's picture (Y) is not changed by tiles.

## 9. Where it sits in the lists

A mod region's row comes after the game's regions in Region Intel, Map Shortcuts, the
Survey Reward List, the Segments tab and the Enemy Index filter. `"after"` (or `"before"`) in the region's entry of
`mod.json` puts it next to a game region or another region instead: Ashen Shoal goes after Primordia (step 1). A build
without region order ignores the key. The names and the rules: [regions.md](regions.md), "Placing a region in the
lists".

## 10. Install and check

The finished mod is a folder in the game's `mods/`:

```
mods/
  romfs-enabled.txt          one line: ashen-shoal
  ashen-shoal/
    mod.json
    minimap/                 6_34.dds 6_35.dds 7_34.dds 7_35.dds
    romfs/
      bdat/common/           BTL_EnBookZone.json FLD_FieldNameList.json FLD_NameCondition.json
                             FLD_WeatherRefer.json FLD_ZoneEnvSe.json MNU_MapZoneInfo.json
                             MNU_ZoneNameConvert.json SEG_ExploreReward.json SEG_TerminalZone-ashen-shoal.json
      bdat/us/common_ms/     F05B0D47.json
      gimmick/@ashen/        arrangement_itempopdata/points.json
      map/ma9990.pieces/     pieces.txt and the files it names
      zone/zone0001/         ashen.json
```

Copy the folder into `mods/` whole and add its line to `romfs-enabled.txt` (or turn it on in the Mods tab). Setup's
**Add archive** takes an archive's `romfs/` folder and, from beside it, `mod.json` ([installer.md](installer.md),
"Mods"); `minimap/` comes along in builds with #416, and before that is copied into `mods/<id>/` by hand. Releases up
to 0.1.23 unpack only `romfs/`: without `mod.json` every table that names a `@region:`, `@flag:`, `@reward:` or
`@row:` is left out, and so is the paint file's region, so with them copy both by hand. Data tables, map pieces and the
region map are read at start-up: a change applies at the next start.

What to look at after a start:

- **The Mods tab** (F1/Esc, Mods): the mod's line in the Mod priority list says what the merges did ("left out",
  "1400 cells painted"), and under the list its region's number and how many flags, rewards and rows it was given, the
  moved ones by name in yellow ([mod-ids.md](mod-ids.md), "How numbers are given").
- **The reports** in `<profile>/bdat-merge/` (`<profile>` is the game's profile folder, `profile/` beside the executable
  unless `--profile` or `XCX_PROFILE_DIR` names another): one per merged file, every left-out change with its reason
  ([bdat-merge.md](bdat-merge.md), "The report"). A table the merge leaves out is the most common mistake: a column name
  the table doesn't have, a `@kind:name` the `mod.json` doesn't declare.
- **The log** (`logs/xcx.log`): `map pieces:` lines (what was built, which mod lost which entry), the region lines, and
  a line for every number moved and every file left out.
- **In the game**: the island's name in the banner and the map's header, its hexagon on the Segments tab, its row in
  Region Intel (hold ZL on the map) and Map Shortcuts (X), its page in the Survey Reward List, its points, and its
  checkbox in the Enemy Index filter.

## Cost

The mod's files cost what each feature's doc says, mostly once at start-up: the hand-out of numbers (a few
milliseconds), the data table merge (cached while the mods stay the same), the region map's paint (about a tenth of a
second, then cached), the map's build from pieces (38 ms for this mod, with its two collision files) and the panels'
layouts (1 to 10 ms each, once). In play, a mod region costs what one of the game's regions does.

## Limits

What a region mod can't do yet without the game's own content:

- **Land.** The recomp has no tool that makes terrain, props or navmesh from the mod's own models or heights: they come
  from the author's own map tools. Collision can be written from the mod's triangles (step 5).
- **The map screen's picture.** The map (Y) draws the game's own picture under a new region; minimap tiles (step 8)
  cover only the field minimap.
- **Enemies of its own.** A region set holds no enemies, and an enemy keeps the region its enemy row names: an enemy
  that shows under the region's Enemy Index checkbox needs an enemy row of the mod's own, whose columns this guide
  doesn't cover.
- **Columns by plain name.** Many columns are known only by their hashes; the cells this guide sets are described in its
  words, and other columns are left as the game or a row of the game's has them.
