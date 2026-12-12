"""Verified XCX DE 2.0.0 sites for a file holder that can cancel another reader's file (runtime/file_cancel.c).

The holder keeps the address of the read it started and cancels it when it is let go. It does not forget the address when
the read fails, and by then the address can belong to another read. Both hooks are entry hooks. Another build gets no
hooks and keeps the game's behavior.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

# The holder's regular step (starts its read, or lets go of it once nobody uses the file).
STEP = 0x31aa04
# The holder's destructor.
DESTROY = 0x31a980
HOOKS = {STEP: 'rt_file_cancel_check(c->x[0]);', DESTROY: 'rt_file_cancel_check(c->x[0]);'}
WORDS = {STEP: 0xd10243ff, DESTROY: 0xa9be7bfd}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; a pinned build whose words differ is an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('File cancel: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'File cancel: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')


def validate_patches(table):
    """An instruction patch on a hooked function's first instruction would replace what the hook sits in front of."""
    for off in table.sites.get('main', {}):
        if off in HOOKS:
            raise ValueError(f'File cancel: patch at the hooked entry main+{off:#x}')
