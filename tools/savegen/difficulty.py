"""How hard a FrontierNav site or a treasure box is to get to: what world.py goes by, the easiest first.

All of it is read at run time from the player's own game files; none of it is stored here.
- FnetVeinList has a rating from 1 to 4 per site: the level the field skill needed in the original release. This edition
  locks no site by it, but it still says how late in the game a site was meant for.
- A site is at the place of its name (visited.py), and the enemies around it are those with a spawn point nearby
  (enemies.py). Tyrants the survey map has don't count: a player walks around those.
- A treasure box has such a rating too, from 1 to 5. At 5 it is locked in this edition as well.

A site's difficulty is the median level of the enemies around it (each at its highest), and ten levels more for each
step of its rating above 1. That is our own rule. Checked against real saves of players still on foot, within a
continent, it puts a site with a probe before one without in about four of five pairs, and the sites' numbers do no
better than chance. Once Skells fly hardly any site is out of the way, and the numbers do a little better.
"""
import math

from enemies import placed as spawns, placement
from gameconst import ZONES
from missions import TEXT_COL
from visited import MAPS, placed
from world import BOX_CLEARS, BOXES, SITE_ROWS

RATING = 'BE82AACE'     # FnetVeinList
STEP = 10               # levels a step of the rating counts for
AROUND = 150.0          # meters


def median(values):
    """The middle one, the upper of two; 0 for none."""
    return sorted(values)[len(values) // 2] if values else 0


def levels_around(world, kind, zone_of, label):
    """{spot: median level of the enemies around it} for the spots of a kind of placement file; zone_of and label:
    {spot: its continent} and {spot: its label there}. One without any has the median of its continent's others."""
    archive, out = world.t.archive, {}
    for zone in sorted(set(zone_of.values()) & set(ZONES)):
        at = {name: spot for name, spot, _, _ in placement(archive, MAPS[zone], kind, placed) or ()}
        spawned = placement(archive, MAPS[zone], 'enemypop', spawns) or {}
        enemies = [(spot, world.level(row)) for row, spots in spawned.items() if row not in world.tyrant_zone
                   for spot in spots]
        near = {}
        for key in (k for k, z in zone_of.items() if z == zone):
            here = at.get(label[key])
            near[key] = here and median([level for spot, level in enemies if math.dist(spot, here) < AROUND])
        usual = median([n for n in near.values() if n])
        out.update({key: n or usual for key, n in near.items()})
    return out


def sites(world):
    """{site: difficulty}. The rating alone where only the table file is there (--bdat): it has no spawn points."""
    veins = world.t.by_id('FnetVeinList')
    text = {p['_id']: (p[TEXT_COL] or '').upper() for p in world.places} if world.t.archive else {}
    around = levels_around(world, 'location', world.site_zone,
                           {s: text[p] for s, p in world.site_place.items()}) if text else {}
    return {site: around.get(site, 0) + STEP * (veins[row][RATING] - 1) for site, row in SITE_ROWS.items()}


def boxes(world):
    """{treasure box: difficulty} of those with a segment on the map."""
    zone_of = {s['evt_clear_value1']: s['zone'] for s in world.segments.values() if s['evt_clear_type'] == BOX_CLEARS}
    label = {i: (r.get(TEXT_COL) or '').upper() for i, r in world.t.by_id(BOXES).items()}
    around = levels_around(world, 'tboxpop', zone_of, label) if world.t.archive else {}
    return {box: around.get(box, 0) + STEP * (world.difficulty(box) - 1) for box in zone_of}
