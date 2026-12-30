"""Reads a save back for the save generator: the flag store, the accepted missions, the item box, the gear worn and the
Skells, out of a dump of the game data object (runtime/save_meta.c, XCX_SAVE_META=1). compare.py judges a save by it.

What the object holds (2.0.0). The lists are the thirteen the game itself sets up (main+0x13b9cc), checked against 77
real saves; the flag store and the accepted list are read by tools/state_log.py's State:
- An item is found by type and id. The first word of its entry packs id (bits 0-12), type (13-18) and count (19-26);
  the bits above are marks, such as 31, set once the player has looked at the item.
- Stackable items: a list per type, 12-byte entries, 24-byte ones for type 30. Augments: 16-byte entries, one
  each. Gear: 0x40-byte entries, one a piece, with the piece's serial at +8.
- Gear worn: seven records of 0x34 bytes in each character entry, in the equipment menu's order. The piece's id (u16;
  the half above it is something else), then serial << 6 | type, which finds the piece in the box.
- Hangar: 60 records of 0x400 bytes, in use when the name at +0xC is set. The frame (CHR_DlList row) is at +0x238, the
  fuel at +0x3FC.
- Items of type 65 are in no list: a byte per id, 0 when not had.
"""
import struct
import sys
from collections import Counter
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import state_log  # noqa: E402
from gameconst import CHAR_BASE, CHAR_SIZE, EQUIP_REC, EQUIP_SLOTS  # noqa: E402

SIZE = 0xB0000                  # the object's bytes, a dump's default length (runtime/flag_store.h GAME_DATA_SIZE)
FLAGS = 0x72E78                 # the flag store in it
STACKS = {26: (0x6D530, 800), 28: (0x6FAB0, 100), 27: (0x6FF60, 300), 29: (0x70D70, 500), 25: (0x72990, 50),
          30: (0x724E0, 50), 31: (0x72BE8, 50)}     # item type -> first entry, entries
STACK_REC, WIDE_REC, WIDE = 12, 24, 30      # WIDE: the type with the longer entries
STACK_MAX = 99                  # the game adds no more to a stack that has this many
AUGMENTS, AUGMENT_REC, AUGMENT_TYPES = (0x696C0, 999), 16, range(20, 25)
GEAR = ((0x1B600, range(10, 15)), (0x2AFC0, range(15, 20)), (0x3A980, range(1, 6)), (0x4A340, (6,)), (0x59D00, (7,)))
GEAR_COUNT, GEAR_REC = 999, 0x40    # Skell armor, Skell weapons, armor, ranged and melee weapons
HANGAR, HANGAR_SLOTS, HANGAR_REC = 0xC35C, 60, 0x400
SKELL_NAME, SKELL_FRAME, SKELL_FUEL = 0xC, 0x238, 0x3FC
CHARACTERS, WORN = 23, 7
TYPE65, TYPE65_IDS = 0x9D864, 255


def u16(d, o):
    return struct.unpack_from('<H', d, o)[0]


def u32(d, o):
    return struct.unpack_from('<I', d, o)[0]


def unpack(word):
    """(id, type, count) of an item entry's first word."""
    return word & 0x1FFF, word >> 13 & 0x3F, word >> 19 & 0xFF


def state(d):
    """The dump's flag store and accepted list, as tools/state_log.py reads them out of a log: value(bits, index) and
    accepted()."""
    at, count = state_log.ACCEPTED, state_log.ACCEPTED_COUNT
    records = {at: d[at:count], count: d[count:count + 4]}
    return state_log.State(bytearray(d[FLAGS:FLAGS + state_log.STORE_SIZE]), records, {}, 'dump', None, [])


def gear(d):
    """Every piece in the box: [(type, id, serial)]."""
    out = []
    for base, types in GEAR:
        for o in range(base, base + GEAR_COUNT * GEAR_REC, GEAR_REC):
            i, typ, n = unpack(u32(d, o))
            if i and typ in types and n:
                out.append((typ, i, u32(d, o + 8)))
    return out


def items(d):
    """Counter {(type, id): how many}: stacks, augments, and gear by the piece."""
    out = Counter((typ, i) for typ, i, _ in gear(d))
    for want, (base, count) in STACKS.items():
        rec = WIDE_REC if want == WIDE else STACK_REC
        for o in range(base, base + count * rec, rec):
            i, typ, n = unpack(u32(d, o))
            if i and typ == want and n:
                out[typ, i] += n
    base, count = AUGMENTS
    for o in range(base, base + count * AUGMENT_REC, AUGMENT_REC):
        i, typ, n = unpack(u32(d, o))
        if i and typ in AUGMENT_TYPES and n:
            out[typ, i] += 1
    return out


def has_type65(d, i):
    return 0 < i <= TYPE65_IDS and d[TYPE65 + i] != 0


def worn(d):
    """{(character, place): (type, id, serial)} of the gear worn: 0 Cross, then pc id; places as grants.EQUIP_SLOT."""
    out = {}
    for who in range(CHARACTERS):
        for place in range(WORN):
            o = CHAR_BASE + who * CHAR_SIZE + EQUIP_SLOTS + place * EQUIP_REC
            i, link = u16(d, o), u32(d, o + 4)
            if i:
                out[who, place] = link & 0x3F, i, link >> 6
    return out


def skells(d):
    """[(hangar place, frame, fuel)] of the Skells."""
    out = []
    for place in range(HANGAR_SLOTS):
        o = HANGAR + place * HANGAR_REC
        if d[o + SKELL_NAME]:
            out.append((place, u16(d, o + SKELL_FRAME), struct.unpack_from('<f', d, o + SKELL_FUEL)[0]))
    return out
