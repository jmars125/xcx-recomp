"""Verified XCX DE 2.0.0 sites for the neutral squad AI hooks (runtime/squad_ai.c), owned by no feature.

Whatever steers the party members' AI follows these hooks in C (squad_ai_follow); with nobody following, each is one load and a return:
- main+0x3d7550, the squad AI scripts' IsEnd native: the first call of their battle step, every frame per fighter (foes too), x1 = the
  fighter's AI object. Followers do their per-member work here (the tick).
- main+0x4dfc0, the engine's "queue this action" function behind the ReserveAct native: x0 = the AI object, w1 = the act (213 = use an
  art), w2..w4 its arguments (for 213: palette slot, 90, 0). A follower may drop the call.
- The three natives the squad scripts retarget with (x1 = the AI object): a follower that keeps a member on a foe skips them.
- main+0x1ef5fc, the setter of the part of its target an actor's hits land on (x0 = the actor, w1 = the part, 0 the body), which the game
  calls about every frame. A follower may name another part.
- main+0x2096b0, the player character's pad step (runtime/pad_step.c), once a frame in the field and in a fight: x2 -> the buttons held, w3 =
  why they don't count for the character just now.
Party AI Positioning hooks the first two too (squad_position.py). These come first (gen.py): a request that is dropped here never reaches it.
Another build gets no hook.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

HOOKS = {
    0x3d7550: 'rt_squad_ai_tick(c);',
    0x4dfc0: 'if (rt_squad_ai_reserve(c)) return;',
    0x3cdf40: 'if (rt_squad_ai_retarget(c, 0)) return;',   # ChoiceTarget
    0x3ce020: 'if (rt_squad_ai_retarget(c, 1)) return;',   # LinkMasterTarget
    0x3d0860: 'if (rt_squad_ai_retarget(c, 2)) return;',   # SetTargetLastLink
    0x1ef5fc: 'rt_squad_ai_part(c);',
    0x2096b0: 'rt_pad_step(c);',
}
WORDS = {0x3d7550: 0xd10103ff, 0x4dfc0: 0xd10243ff, 0x3cdf40: 0xd10143ff, 0x3ce020: 0xd100c3ff, 0x3d0860: 0xd100c3ff, 0x1ef5fc: 0x39434008,
         0x2096b0: 0xd101c3ff}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; differing words there are an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Squad AI: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Squad AI: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')
