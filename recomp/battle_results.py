"""Verified XCX DE 2.0.0 sites for Battle results (runtime/battle_results.c, XCX_BATTLE_RESULTS).

At a battle's end the game asks two menu pieces whether they still show a notice (Rank Up; Art or Skill Acquired) and
opens the Battle Spoils window only when both are done. One entry hook on each question, each asked from one place
(main+0x693fc, main+0x6940c), and one on the update of each of the two pieces, so it can be held from the last kill
until the window is closed. Each question visits its piece with a functor whose vtable and visitor sit beside that
piece's own code: main+0x92ddb0 (vtable main+0x1c7eaa8, visitor main+0x815240) beside the Acquired notices' update
main+0x8136b0 (vtable entry at main+0x1c7e860); main+0x92e1b0 (main+0x1c810b0, main+0x835d40) beside the Rank Up
banner's update main+0x833be0 (main+0x1c80df0). Each hook reads one flag and returns at Original. An instruction patch on a first
instruction is fine: the hook stays in front of it. Another build gets no hook.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

HOOKS = {
    0x92ddb0: 'if (rt_battle_results_ask(c)) return;',       # is an Art / Skill Acquired notice still up
    0x92e1b0: 'if (rt_battle_results_ask(c)) return;',       # is the Rank Up banner still up
    0x833be0: 'if (rt_battle_results_hold(c)) return;',      # the Rank Up banner's update
    0x8136b0: 'if (rt_battle_results_hold(c)) return;',      # the Acquired notices' update
}
WORDS = {0x92ddb0: 0xd100c3ff, 0x92e1b0: 0xd100c3ff, 0x833be0: 0xa9be7bfd, 0x8136b0: 0xa9be7bfd}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; differing words there are an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Battle results: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Battle results: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')
