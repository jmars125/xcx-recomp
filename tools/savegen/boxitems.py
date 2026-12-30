"""Gear as entries of the item box: what a member brings along on joining (docs/save-generator.md, "What a state
holds").

What a save holds (2.0.0, read off 54 real saves of 7 players):
- An owned piece is an entry of 0x40 bytes in its kind's list: u32 id | type << 13 | count << 19 | seen << 31, u32 time,
  u32 serial, then 0x2C bytes that the slot record of a worn piece repeats: three battle traits (u16), six augment
  slots (u16, 0 open and empty, 0xFFFF not open), two bytes of zeros, and the augment item in each slot (u32).
- A slot record of a character: the piece's id, serial << 6 | type, then those 0x2C bytes; without a piece, id, serial
  and type are 0 and no augment slot is open.
- A member who has not joined wears the pieces its DEF_PcList row names, without a serial, and the box doesn't have them
  (1,906 of 1,906). Joining puts them in the box: of the pieces a recruit still wears from that row, all 578 are there,
  with the traits and augment slots of the piece's own row.
"""
from gameconst import CHAR_BASE, CHAR_SIZE, EQUIP_SLOTS, EQUIP_REC, GEAR_ENTRY, GEAR_LISTS, GEAR_SERIALS
from grants import EQUIP_SLOT
from shopgear import covers

# DEF_PcList: what a member wears before joining, by item type
STARTING = {6: '48D89D65', 7: '600A3E79', 2: '210EA692', 1: 'CA2C1323', 3: '8C5AF281', 4: 'D2D5A9C0', 5: 'C25D95D5'}
TRAITS = '566D4EF4', '9D6D0F49', '02E6E21C'     # WPN_PcList and AMR_PcList: the traits a piece comes with
OPEN_SLOTS = '64B8F2A5'                         # the same tables: the augment slots it comes with
FROM_THE_START = 11,                            # Elma joins in the prologue: a new game's box has her pieces
# Each member's piece has a place and a serial of its own, whoever else is recruited, so a state put on a save made with
# another one finds its pieces again. The places count down from the last one the game lists while nobody has joined
# (fields.joined_flags). In 6 of the 54 saves the armor list, which has gaps, reaches them; the weapon lists never do.
# The serials are past what real saves hold (up to 1,262).
LAST_PLACE, FIRST_SERIAL = 788, 1000000
# Set in the count of serials given out, so that what the game or a grant adds later comes after ours: a grant's equip
# takes the piece with the highest serial (runtime/dev_grant.c, equip). As one bit it never lowers a count.
COUNT_BIT = 21
TIME = 1               # when it was obtained: before anything the base save got after its start, whatever its clock
SEEN = 1 << 31         # no "new" mark in the menu
NO_PIECE = dict.fromkeys((*TRAITS, OPEN_SLOTS), 0)


def shared(row):
    """The 0x2C bytes a box entry and a slot record have in common, as u32s, for a new piece of this table row."""
    slots = [0] * row[OPEN_SLOTS] + [0xFFFF] * (6 - row[OPEN_SLOTS])
    halves = [row[c] for c in TRAITS] + slots + [0]
    return [a | b << 16 for a, b in zip(halves[::2], halves[1::2])] + [0] * 6     # no augments


def empty_covered(st):
    """Nothing worn in the places a suit named with --gear covers (grants.Grants.covered)."""
    for pc, typ in st.covered:
        at = CHAR_BASE + pc * CHAR_SIZE + EQUIP_SLOTS + EQUIP_SLOT[typ] * EQUIP_REC
        st.data.update({at + 4 * x: ('u32', v) for x, v in enumerate([0, 0, *shared(NO_PIECE)])})


def join(st, tables, named=()):
    """Every recruited member owns the pieces it joins with and wears them, except in the places `named`, (pc id, item
    type), which a grant fills. Returns the members this was done for."""
    start = tables.by_id('DEF_PcList')
    pieces = {**dict.fromkeys(range(1, 6), tables.by_id('AMR_PcList')),
              **dict.fromkeys((6, 7), tables.by_id('WPN_PcList'))}
    numbers = dict.fromkeys(GEAR_SERIALS, 0)          # the five armor kinds share a list

    def write(at, words):
        for x, v in enumerate(words):
            st.data[at + 4 * x] = ('u32', v)

    joined = st.roster - set(FROM_THE_START)
    for pc in sorted(st.g.members.keys() - set(FROM_THE_START)):
        for typ, column in STARTING.items():
            i, base, link = start.get(pc, {}).get(column, 0), GEAR_LISTS[typ], 0
            n = numbers[base]
            numbers[base] += i > 0
            if pc not in joined:
                continue
            both = shared(pieces[typ][i] if i else NO_PIECE)
            if i:
                write(base + (LAST_PLACE - n) * GEAR_ENTRY,
                      [i | typ << 13 | 1 << 19 | SEEN, TIME, FIRST_SERIAL + n, *both, 0, 0])
                link = FIRST_SERIAL + n << 6 | typ
                st.data_or[GEAR_SERIALS[base] + COUNT_BIT // 8] = 1 << COUNT_BIT % 8
            if i and any((pc, ty) in named for ty in covers(pieces[typ][i])):
                i, link, both = 0, 0, shared(NO_PIECE)       # a suit comes off for a piece named under it
            if (pc, typ) not in named:
                write(CHAR_BASE + pc * CHAR_SIZE + EQUIP_SLOTS + EQUIP_SLOT[typ] * EQUIP_REC, [i, link, *both])
    return sorted(joined)
