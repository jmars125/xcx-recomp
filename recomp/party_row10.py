"""Verified XCX DE 2.0.0 sites for a tenth row of the main menu's sub-list (runtime/party_row10.c, docs/menu-rows.md).

The Party list shows nine rows once the save has a Skell, all the menu's view has. A mod's page in that list needs one more:
these entry hooks send the view's functions on a row to a row of ours when they are asked for the tenth. All of them read and
write memory and call the game's functions through rt_call. Another build gets no hooks and keeps nine rows.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

KINDS = ('BIND', 'UNBIND', 'STEP', 'COUNT', 'ROW', 'SELECTED', 'DESELECT', 'SELECT', 'DOT', 'SET_DOT')   # party_row10.h's enum
# Each hooked entry: its first instruction, and what it is to rt_party_row10, in the order it is asked.
SITES = {
    0x66ab00: (0xd10203ff, ['BIND']),             # the footer is bound, the last step of the view's set-up
    0x669c50: (0xa9be7bfd, ['UNBIND']),           # the view's end
    0x66ba60: (0xa9be7bfd, ['STEP']),             # every row's animation, once a frame
    0x66be9c: (0xd10143ff, ['COUNT']),            # plays lay%02d for the number of rows
    0x66bee8: (0xa9bd7bfd, ['ROW']),              # a row's label; mod_menu.py hooks it too, before this
    0x66bf80: (0x7100043f, ['ROW']),              # grays a row
    0x66c0e8: (0x7100043f, ['ROW']),              # is it grayed
    0x66c134: (0x7100043f, ['SET_DOT', 'ROW']),   # shows or hides its red dot
    0x66c27c: (0xa9bc7bfd, ['SELECTED']),         # plays the chosen animation
    0x66c380: (0xb94d1008, ['SELECTED']),         # highlights the selected row again
    0x66c3d4: (0xb94d1008, ['SELECTED']),         # is the chosen animation still running
    0x66c208: (0xa9be7bfd, ['DESELECT']),
    0x66c16c: (0xa9bd7bfd, ['SELECT']),
    0x83bbc0: (0xa9bc7bfd, ['DOT']),              # (menu, level, child): has this row the red dot
}
WORDS = {off: word for off, (word, _) in SITES.items()}
HOOKS = {off: ' '.join(f'if (rt_party_row10(c, {KINDS.index(k)})) return;' for k in kinds) for off, (_, kinds) in SITES.items()}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; a pinned build whose words differ is an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Tenth menu row: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Tenth menu row: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')


def validate_patches(table):
    """An instruction patch on a hooked function's first instruction would replace what the hook sits in front of."""
    for off in table.sites.get('main', {}):
        if off in HOOKS:
            raise ValueError(f'Tenth menu row: patch at the hooked entry main+{off:#x}')
