# Region paint files

The world's region map, `zone/zone0001.atr`, says which map region every 10 m cell of Mira belongs to: the game reads
it for the region banner, the map's header, the Segments tab and the region's survey. A region mod puts its region on
its land by painting cells of that map. It ships only the cells it paints, as runs in a small JSON file, instead of a
copy of the game's 4 MB map. Every enabled mod's paint goes onto the game's own map when the game reads it, so two
region mods on different land are both on it.

## The file

A paint file sits in the mod's `romfs` folder, next to where the map would be, in a folder named after it:
`romfs/zone/zone0001/<any name>.json`. A mod may have several (one per region, for example).

```json
{
  "size": [2000, 2000],
  "runs": [
    [1870, 500, 36, "@region:cinder-isle"],
    [1870, 536, 44, "@region:cinder-reef"],
    [1871, 500, 36, 2]
  ]
}
```

- **`runs`**: each run is `[row, col, len, region]`: `len` cells of row `row`, from column `col` on. A run never wraps
  onto the next row: the part past the row's end is cut off and reported, as is a run that starts outside the map.
- **`region`**: a region id, 0 to 255, or `"@region:<name>"`, a region of the mod's own by the name its `mod.json`
  gives it, painted with the number that region was handed out ([mod-ids.md](mod-ids.md)). A region of the game's is
  its id; a mod's region by number leaves the mod out ([mod-ids.md](mod-ids.md), "Only names for what a mod adds").
- **`size`** (optional): the map's width and height the runs were made for. A file made for another size is left out.

A file with a mistake in it is left out as a whole: none of its cells are painted, and the report says why. Mistakes
are: not JSON, bigger than 64 MiB, a key twice, a run that isn't three whole numbers and a region, a row, column or
`len` past 2^31 - 1, `len` 0, a region past 255, a name with no number, and a key this version
doesn't know. That last one means a check that a later version adds can't be skipped and paint the wrong place.

Builds from before paint files ignore them, and the region then has no cells there.

## Cells

The map is a 32-byte header (`zatr`, then its width and height as u16 at bytes 20 and 22: 2000 x 2000) and one
region byte per cell, row by row. The game finds a point's cell by rounding toward zero:

- `col = trunc(trunc(x) / 10) + width / 2`, `row = trunc(trunc(z) / 10) + height / 2`, then clamped to the map's
  edge (a point outside the map reads the edge cell).
- So the map covers -10 km to +10 km both ways, and the middle row and column (1000) are 20 m wide (-10 to 10 m),
  every other cell 10 m: column 1001 is x 10 to 20, column 999 is x -20 to -10.

`tools/region_paint.py` uses this rule, so a run lands where the game will look.

## How mods combine

When the game reads the map and any enabled mod has a paint file for it (or two or more mods have a whole copy), the
map is put together from the game's own copy:

1. Mods go lowest priority first (the bottom of the Mods tab's list first), so a higher mod's cell wins.
2. Per mod, the cells its whole copy changes (if it has one and it has the game's size), then its paint files in name
   order (letter case ignored), so a later file paints over an earlier one of the same mod.
3. The result is kept in `<profile>/bdat-merge/` and used again while its inputs stay the same, as the data tables are
   ([bdat-merge.md](bdat-merge.md)).

One mod with a whole copy and no paint anywhere: its copy is used as it is, unless its region numbers were moved
([mod-ids.md](mod-ids.md)): then its cells are painted with the numbers given. A file patch of the map
(`zone/zone0001.atr.xpatch`, [file-patches.md](file-patches.md)) is used only while no mod has a paint file and one
mod at most a whole copy, and as the mod has it (its region numbers are not moved); otherwise it is not used and the
log says so. Paint files are the way to change some cells, and the only way for a mod with a
`mod.json` to give cells to a region it adds ([mod-ids.md](mod-ids.md), "Only names for what a mod adds").

## The report

The map's report (`<profile>/bdat-merge/<32 hex digits>-zone_zone0001.atr.txt`) lists, per mod, the lines below. In the
Mods tab's **Mod priority** list a mod that painted cells has a tag after its name ("6400 cells painted", with any
left-out count); selecting the tag shows its lines.

- `raster: <mod>: N cell(s) painted`: cells the mod painted that no higher mod painted again.
- `left out: <mod>: N of its raster cells: a mod higher in priority paints them`: cells a higher mod painted with
  another region (a higher mod painting the same region takes the cell without counting it).
- `left out: <mod>: N run(s) or parts of runs past the raster's edge`.
- `left out: <mod>: paint file <name>.json: <why>`: a file not used at all.
- `left out: <mod>: its raster is not the game's size or layout; not combined`: a whole copy that doesn't fit. It is
  served as it is only when nothing at all can be used (below), as a lone whole copy always is.

When nothing at all can be used, no report is written: the game's log and the Mods tab say why each was left out,
and the whole copy of the highest mod that has one is served, else the game's own map.

## Making a paint file

`tools/region_paint.py` writes paint files from shapes of the mod's own: it never reads the game's map. It creates any
missing folders on the output path, so it can write straight into a new mod (`romfs/zone/zone0001/land.json`).

```
python tools/region_paint.py polygon reef.json --region "@region:cinder-reef" --points "-4650,8700 -4200,8700 -4200,9500 -4650,9500"
python tools/region_paint.py mask land.json --region "@region:cinder-isle" --image land.png --affine 20,0,-6000,0,20,7000
python tools/region_paint.py polygon all.json --into land.json --region "@region:cinder-reef" --polygon shore.json
python tools/region_paint.py info all.json
```

- `polygon`: every cell whose center lies inside the polygon (X,Z points in world meters, or a JSON file of
  `[[x, z], ...]`).
- `mask`: every cell whose center falls on a mask pixel of at least `--threshold` (128) in `--channel` (the last: alpha,
  or the gray). `--affine A,B,C,D,E,F` maps a pixel (px, py) to world `x = A px + B py + C`, `z = D px + E py + F`;
  any invertible map works, turned or mirrored (a mask turned by angle c and mirrored is `s cos c, s sin c, X0, s sin c,
  -s cos c, Z0` for pixels of s meters).
  Masks need no extra packages for PGM and PPM files; other images (PNG and the like) need Pillow.
- `--into` starts from an existing paint file, so later shapes paint over earlier ones.
- `info`: the cells per region and their world extent.

## Cost and limits

- The map is put together once per set of inputs: about a tenth of a second for the 4 million cells, three full-map
  mods included, then reused. It happens on the game's loading thread when the game first reads the map, at
  start-up.
- The game reads the map at start-up, so a paint change applies at the next start.
- One byte per cell: region ids 0 to 255, as the far regions ([regions.md](regions.md)).
- Only the world map `zone/zone0001.atr`. A region outside it (past 10 km) has no cells to paint.
