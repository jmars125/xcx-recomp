"""Verified XCX DE 2.0.0 sites for Bigger Item Stacks (runtime/stack_size.c, XCX_STACK_SIZE): how many of one item a stack holds.
Another build gets no hooks.

An item entry's first word holds the row (bits 0-12), the item type (13-18) and the count (19-26, so 255 is the most
the save can hold). Two functions compare a count with the game's 99:
  can-add main+0x13d190 (w19 = the item type)
    main+0x13d518  ubfx w8, w8, #19, #8    the count, then cmp w8, #99: room below it. The count read is replaced by one
                                           on the same side of 99 as the count is of the mod's 255
  add main+0x13ccb0 (w8 = the entry's first word)
    main+0x13d0c4  ubfx w10, w8, #19, #8   the count, then cmp w10, #98: refused above it. Replaced the same way
    main+0x13d0d4  lsl w10, w10, #19       past the check: the entry's own count again, which the game adds one to
The Material Market's list (held, the most, both per row) refuses a row unless held < most. The most is the bag list's own
limit field, 99; nothing else reads it as a number:
  main+0x6e8244  str w0, [sp, #0x48]       w28 = the item type. The stored limit is replaced by the mod's 255
The battle item menu shows a count of at most 99:
  main+0x5b3024  mov w8, #99               w2 = the count, then csel w2, w2, w8 below 99. The 99 becomes the count when that
                                           is more
The quantity box (one object, main+0x6c6e14..0x6cf400) works the room out by itself. Its mode is at +0xf8 (0: sell, up to
+0x15c; 3: the Material Market, which only sells materials), the amount at +0x158, what is held at +0x160:
  room to buy = 99 - held, in five places (`mov w9, #99; sub w, w9, w8`): the 99 becomes 255, or what is
    held when that is more, so the room is never below zero
    main+0x6c7e1c set-up, 0x6cc0c4 can buy at all, 0x6cdbc4 and 0x6ce130 clamp after a move, 0x6ce674 up and down
    (there the 99 is in w8 and what is held in w21)
  after a purchase, main+0x6cf2ec (w8 = held): cmp w8, #99; at 99 or more the next amount is 99 - held, else 1. The held
    count is replaced by 0 or 99
  the number of digits (+0x16c) stays the game's 2: this layout has no third field, so 112 shows as 11 and 2, the 11
    small in the tens' place
  up and down change one digit and never the next one, and the box has no hundreds column. main+0x6ce744 (w10 = the
    amount over the column's 10 or 1, one up or down with its last digit wrapped; w8 = the amount, w9 = the column, w21 =
    the most, bit 0 of w20 = down): past 99 the tens carry into the hundreds
  Trade (main+0x6ced90) takes the tickets for the whole amount without asking for the room again. The market then adds the
    copies one at a time through the bag's add, in one loop (main+0x6e7024 loads how many, 0x6e7034..0x6e7050 adds,
    0x6e7054 is the first instruction after it). From the first to the last of these the bag takes 255 of a material
    whatever the mod's switch says by then
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

CAN_ADD = 0x13d518
CAN_ADD_CHECK = 0x13d51c
ADD = 0x13d0c4
ADD_CHECK = 0x13d0cc
ADD_COUNT = 0x13d0d4
MARKET_MOST = 0x6e8244
BATTLE_ITEM_TEXT = 0x5b3024
BUY_ROOM = (0x6c7e1c, 0x6cc0c4, 0x6cdbc4, 0x6ce130)   # mov w9, #99, then sub w, w9, w8
BUY_ROOM_STEP = 0x6ce674                              # mov w8, #99, then sub w21, w8, w21
BOUGHT = 0x6cf2ec                                     # ldr w8, [x19, #0x160], then cmp w8, #99
STEP = 0x6ce744                                       # add w10, w12, w10, uxtb
TRADED = 0x6e7024                                     # ldr w8, [x20, #0xc]: the copies paid for
TRADED_END = 0x6e7054                                 # ldrsw x8, [x19, #0x10c], past the loop
AFTER = {CAN_ADD: 'c->x[8] = stack_size_seen((uint32_t)c->x[19], (uint32_t)c->x[8]);',
         ADD: 'c->x[10] = stack_size_seen((uint32_t)c->x[8] >> 13 & 63, (uint32_t)c->x[10]);',
         ADD_COUNT: 'c->x[10] = (uint32_t)c->x[8] & 0x7f80000u;',
         MARKET_MOST: 'ST32(c->sp + 0x48, stack_size_most((uint32_t)c->x[28], (uint32_t)c->x[0]));',
         BATTLE_ITEM_TEXT: 'if ((uint32_t)c->x[2] > 99) c->x[8] = (uint32_t)c->x[2];',
         **{a: 'c->x[9] = stack_size_box_most((uint32_t)c->x[8]);' for a in BUY_ROOM},
         BUY_ROOM_STEP: 'c->x[8] = stack_size_box_most((uint32_t)c->x[21]);',
         BOUGHT: 'c->x[8] = stack_size_box_held((uint32_t)c->x[8]);',
         STEP: 'c->x[10] = stack_size_box_step(LD32(c->x[19] + 0xf8), (uint32_t)c->x[8], (uint32_t)c->x[9], '
               '(uint32_t)c->x[21], (uint32_t)c->x[20] & 1, (uint32_t)c->x[10]);',
         TRADED: 'stack_size_trade(1);', TRADED_END: 'stack_size_trade(0);'}
# the compares and subtractions are not hooked, but the replaced values only make sense for exactly these
WORDS = {CAN_ADD: 0x53136908, CAN_ADD_CHECK: 0x71018d1f, ADD: 0x5313690a, ADD_CHECK: 0x7101895f, ADD_COUNT: 0x530d314a,
         MARKET_MOST: 0xb9004be0, 0x5b3020: 0x71018c5f, BATTLE_ITEM_TEXT: 0x52800c68, 0x5b302c: 0x1a883042,
         0x6c7e1c: 0x52800c69, 0x6c7e20: 0x4b080135, 0x6cc0c4: 0x52800c69, 0x6cc0c8: 0x4b080134,
         0x6cdbc4: 0x52800c69, 0x6cdbc8: 0x4b080135, 0x6ce130: 0x52800c69, 0x6ce134: 0x4b080135,
         0x6ce674: 0x52800c68, 0x6ce678: 0x4b150115, 0x6ce744: 0x0b2a018a, 0x6ce748: 0x1b092d49,
         0x6cf2ec: 0xb9416268, 0x6cf2f4: 0x71018d1f, 0x6cf2fc: 0x52800c69, 0x6cf300: 0x4b080128,
         TRADED: 0xb9400e88, 0x6e702c: 0x5400014b, 0x6e7044: 0x97e95e1e, 0x6e7050: 0x54ffff28, TRADED_END: 0xb9810e68}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; differing words there are an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Bigger Item Stacks: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Bigger Item Stacks: instruction mismatch at main+{offset:#x}')
    return True


def after(mod, address):
    """C to run after the instruction at address, or None."""
    return AFTER.get(address - mod.base)


def validate_patches(table):
    """An instruction patch on a hooked instruction would drop the hook (a patched word gets no after hook), and one on
    a compare would change what the hooks answer."""
    for off in table.sites.get('main', {}):
        if off in WORDS:
            raise ValueError(f'Bigger Item Stacks: patch at the hooked site main+{off:#x}')
