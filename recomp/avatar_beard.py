"""Verified facial-hair hooks for the character creator, XCX DE 2.0.0 only (docs/character-creator-beards.md).

The creator's Mustache and Beard grids have two items (none, one icon). These hooks make them longer, one item per facial-hair
style of the head models made by tools/beard_mod.py, and pick which style the avatar's head draws:
  main+0x962e24  entry: the setter of one named head component's float (higeUA.. higeDD and the style components higeU<n>,
                 higeD<n>); runtime/avatar_beard.c decides which components draw
  main+0x32c8a4  entry: the facial-hair loop of the model controller (controller in x0); notes which controller is being set
  main+0x768d50  entry: the creator UI's per-frame update (UI object in x0): grid cursor, preview, state reset
  main+0x76e204  after `ldp x9, x8, [sp, #24]` of the Mustache grid's item loop (main+0x76dd90): the id vector's end is moved
  main+0x76e3f4  the same for the Beard grid
  main+0x76e26c  after `mov w26, w22` in the Mustache loop: the id of an item past the vector's end
  main+0x76e45c  the same for the Beard loop
  main+0x778d3c  after `str w20, [x19, #0x714]` in the creator's pick handler (main+0x778b90): the Mustache item the player picked
  main+0x778d78  after `str w20, [x19, #0x718]`: the Beard item
  main+0x76a000  after `str w8, [x20, #0x718]` in the loader of the creator's words from a record (main+0x769ee0, record in x19,
                 UI in x20): the picked item (the game keeps only on/off) is put back
  main+0x76e230  after `ldr x28, [x19, #0x3f38]` where the Mustache loop's ways of getting an item's id meet (main+0x76e420 for the Beard): the id is final, native icons set it
  main+0x5ac3d0  after `ldrh w22, [x8, #2]` in the grid widget's item-icon setter (main+0x5ac2b0, one call per item): the item's icon kind;
                 a style item of the Mustache or Beard grid is drawn from the hair icon sheet (kind 0)
  main+0x546aec  entry: the icon cell of an icon id (struct {u32 id, u16 kind} in x0); a style item's virtual id answers the cell its picture is painted on
"""
import avatar_hair

WORDS = {0x962e24: 0xf9400808,   # ldr x8, [x0, #0x10]: the setter of a component's float
         0x32c8a4: 0xd10143ff,   # sub sp, sp, #0x50: the facial-hair loop
         0x768d50: 0xa9be7bfd,   # stp x29, x30, [sp, #-32]!: the creator UI's update
         0x76e204: 0xa941a3e9,   # ldp x9, x8, [sp, #24]: Mustache items, the id vector's begin and end
         0x76e3f4: 0xa941a3e9,   # the same, Beard items
         0x76e26c: 0x2a1603fa,   # mov w26, w22: Mustache loop, the item's id is its index
         0x76e45c: 0x2a1603fa,   # the same, Beard loop
         0x778d3c: 0xb9071674,   # str w20, [x19, #0x714]
         0x778d78: 0xb9071a74,   # str w20, [x19, #0x718]
         0x76a000: 0xb9071a88,   # str w8, [x20, #0x718]
         0x76e230: 0xf95f9e7c,   # ldr x28, [x19, #0x3f38]: where the Mustache loop's two ways of getting an item's id meet
         0x76e420: 0xf95f9e7c,   # the same, Beard loop
         0x5ac3d0: 0x79400516,   # ldrh w22, [x8, #2]: the icon kind of the matched pair
         0x546aec: 0xb9400008}   # ldr w8, [x0]: the icon id's reader of the cell number


def validate_patches(table):
    """An instruction patch on a hook's site would replace the instruction the hook is verified against and sits beside."""
    for off in table.sites.get('main', {}):
        if off in WORDS:
            raise ValueError(f'Avatar beard: patch at the hooked site main+{off:#x}')


def verified(mod):
    if mod.name != 'main' or mod.nso.build_id != avatar_hair.BUILD:
        return False
    if mod.nso.source_sha256 != avatar_hair.SHA256 or mod.base != 0x7000000000:
        raise ValueError('Avatar beard: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Avatar beard: instruction mismatch at {offset:#x}: {mod.word(mod.base + offset):#010x}')
    return True


def entry(mod, address):
    offset = address - mod.base
    if offset == 0x962e24:
        return 'avatar_beard_component(c);'
    if offset == 0x32c8a4:
        return 'avatar_beard_ctl(c);'
    if offset == 0x768d50:
        return 'avatar_beard_tick(c);'
    if offset == 0x546aec:
        return 'if (avatar_beard_iconno(c)) return;'
    return ''


def after(mod, address):
    """C to run after the instruction at address (in the generated function that holds it), or None."""
    offset = address - mod.base
    if offset in (0x76e204, 0x76e3f4):   # x9 = begin, x8 = end of the id vector at sp+24
        return f'c->x[8] = c->x[9] + 4ull * avatar_beard_count(c->x[19], {7 if offset == 0x76e204 else 8}, (uint32_t)((c->x[8] - c->x[9]) >> 2));'
    if offset in (0x76e26c, 0x76e45c):   # w26 = the item's index, the id of an item the vector has none for
        return f'c->x[26] = avatar_beard_item(c->x[19], {7 if offset == 0x76e26c else 8}, (uint32_t)c->x[22], (uint32_t)c->x[26], c->sp + 24);'
    if offset == 0x778d3c:
        return 'avatar_beard_pick(c->x[19], 1, (uint32_t)c->x[20]);'
    if offset == 0x778d78:
        return 'avatar_beard_pick(c->x[19], 0, (uint32_t)c->x[20]);'
    if offset == 0x76a000:
        return 'avatar_beard_loaded(c->x[20], c->x[19]);'
    if offset in (0x76e230, 0x76e420):   # the item's id is final here (w26): a style item gets its virtual id (native icons), whether or not the game's id vector had the entry
        return f'c->x[26] = avatar_beard_id(c->x[19], {7 if offset == 0x76e230 else 8}, (uint32_t)c->x[22], (uint32_t)c->x[26]);'
    if offset == 0x5ac3d0:   # x10 = the item's kind, x23 = the item array, x24 = the item's index; x22 = the icon kind just loaded
        return 'c->x[22] = avatar_beard_iconkind((uint32_t)c->x[10], c->x[23] + (uint64_t)(int64_t)(int32_t)c->x[24] * 12, (uint32_t)c->x[22]);'
    return None
