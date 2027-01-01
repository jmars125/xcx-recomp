"""Verified XCX DE 2.0.0 site for Skell flight music (runtime/skell_music.c, XCX_SKELL_FLIGHT_MUSIC).

One entry hook on the function that updates the battle director's Skell flight track (main+0xe0ad4; x0 the battle
director, w1 flying 0/1). When disabled, clearing w1 causes it to clear the flight track buffer (+0x1d8/+0x258) and
return early with bit 6 set so the area's field music stays on Layer 0. An instruction patch on the first instruction
is fine: the hook stays in front of it. Another build gets no hooks.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

HOOKS = {0xe0ad4: 'rt_skell_music_flight(c);'}
WORDS = {0xe0ad4: 0xa9bc7bfd}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; differing words there are an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Flight music: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Flight music: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')