"""Gear a shop sells, for `--gear shop`: per place the best piece a character's level and class allow.

What the game's tables and 54 real saves say (2.0.0):
- SHP_WpnPC and SHP_AmrPC name the pieces shops sell. A shop has a piece once its arms maker is open and at the piece's
  maker level. The first two makers are open in a new game, and at their first level sell every weapon kind and armor
  slot in level steps up to 60 and 55. Only their pieces are taken, so a choice asks nothing of the base save.
- A piece needs a level (EquLv): none of 4,919 worn pieces is above its wearer's.
- An armor row has a mark per place it covers. Suits cover arms or legs too: 73 characters in the saves wear one, none
  with a piece in a place it covers. The shop choice leaves suits out, as every place gets a piece of its own.
- A class has one ranged and one melee weapon kind. All 1,381 weapons members wear are of their class's two.
"""
from classes import MEMBER_CLASS
from gamefiles import murmur3

MAKER, OPEN_MAKERS, MAKER_LEVEL = '787020A7', (1, 2), '%08X' % murmur3('MakerLv')
LEVEL, WEAPON_KIND = '%08X' % murmur3('EquLv'), '%08X' % murmur3('TypeWpn')
ATTACK, DEFENSE = '%08X' % murmur3('Damage'), 'F5797DE2'
NOT_PIECES = '_id', 'DBEA0DF4'       # the shop tables' own columns: row number and name hash; the others are piece ids
COVERS = '2C4E362F', '23EF6075', 'CE09AD79', 'F662067D', '3CA97182'     # AMR_PcList: a mark per armor type 1 to 5
CLASS_KINDS = {6: '8D8631DD', 7: '66CA49D3'}      # CHR_ClassInfo: the class's ranged and melee weapon kind


def covers(row):
    """The armor types whose places a gear row takes; none for a weapon."""
    return {ty for ty, c in enumerate(COVERS, 1) if row.get(c)}


def stock(tables, gear_type):
    """{(item type, weapon kind, 0 for armor): [(attack or defense, level, -id)]} of what the open makers sell."""
    out = {}
    for shop, table, kind, power in (('SHP_WpnPC', 'WPN_PcList', 'weapon', ATTACK),
                                     ('SHP_AmrPC', 'AMR_PcList', 'armor', DEFENSE)):
        rows = tables.by_id(table)
        for i in {v for r in tables.rows(shop) for c, v in r.items() if c not in NOT_PIECES} & rows.keys():
            r = rows[i]
            if r[MAKER] in OPEN_MAKERS and r[MAKER_LEVEL] == 1 and len(covers(r)) < 2:
                key = gear_type(kind, i), r[WEAPON_KIND] if kind == 'weapon' else 0
                out.setdefault(key, []).append((r[power], r[LEVEL], -i))
    return out


def choose(tables, gear_type, levels, cross_class):
    """[(who, item type, id)] for {who: level}, who being 0 for Cross or a pc id: of what their level allows, the best
    attack or defense, then the highest level, then the lowest id. Without a class Cross gets armor only."""
    sold, classes, out = stock(tables, gear_type), tables.by_id('CHR_ClassInfo'), []
    for who, level in sorted(levels.items()):
        cls = MEMBER_CLASS[who] if who else cross_class
        kinds = {ty: classes[cls][c] for ty, c in CLASS_KINDS.items()} if cls else {}
        for key in [*kinds.items(), *((ty, 0) for ty in range(1, 6))]:
            fits = [p for p in sold.get(key, ()) if p[1] <= level]
            if fits:
                out.append((who, key[0], -max(fits)[2]))
    return out
