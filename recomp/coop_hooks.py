"""Verified XCX DE 2.0.0 sites of the co-op provider: where the built-in co-op add-on runs the game's own play session
(runtime/coop_game.c, docs/sim-online/provider.md).

The online controller's update (main+0x45fd50) is the step the session belongs to: the adapter runs right after the
call at main+0x45fd80.

A start goes through the game's own functions, and four places in them ask for something only the online service has:
the two inner functions that build a session around the network library's backend (main+0x3bb5f0 as host, main+0x3bbe90
joining), the service's configuration (main+0x4df2a0) and "is the network there" (main+0x3b5fbc). The session's
messages go through the messaging service's three functions on a topic: its allocator (main+0x1017e50), subscribe
(main+0x1017ce0) and publish (main+0xbef940).

Four more are for the players (runtime/coop_players.c, docs/sim-online/players.md): the step after a player's object was
read (main+0x43ebbc), where another game's player is given its party entry here; the queue of records for the other
games (main+0x4568d0), which an online mission's own state does not enter; the function that builds a party member again
after a change of gear (main+0x12bae0), which only takes note that this game's player looks different; and the one that
writes a save (main+0xffa4), before which the save's party list gets back the members that are away. And one for the
owner's Active Members screen: "is this party member free" (main+0x1f8254), which the main menu asks of each entry's
character before it lets the player open the screen, and which a character another game drives cannot answer here. And
one for the owner's fast travel (main+0x128bc0), which notes the skip travel id when the map asks for it (the call at
main+0x562bcc), so the other games can make the same travel. And one for lifts: a lift platform's update (main+0x38fdc8), where the
platform follows the other games' platforms of its lift (runtime/coop_lift.c, docs/sim-online/world.md). And five for
the owner's enemies (runtime/coop_enemies.c, docs/sim-online/enemies.md): a placement's spawning update
(main+0x383e40), which does not run on another game while the session is up, so its waiting spawns stay queued; an
enemy's spawn (main+0x384c60), where a placement's spawn on the owner's game makes a network enemy; an enemy body's
factory (main+0xfcc90) and the placement's set-up of the body it spawned (main+0x384f70), which note where the bodies that are
spawned locally come from; and an enemy object's step after a read (main+0x43b77c), where another game notes the
owner's enemies to build copies of.
Each hook is at the function's entry, answers only for a session of the add-on's, and otherwise leaves the function as
it is.

When a station leaves, the game takes the number of its player for a party entry and removes the character and the
Skell that stand there (main+0x44661c), which is right in a mission only. The two calls that look them up
(main+0x44663c, main+0x446664) get a number without an entry instead. When a session is over, the game
tells a part of the world (the call at main+0x446e78), which is gone once the player is back at the title: the call is
left out then. Another build gets no hook.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

UPDATE_CALL, UPDATE_TARGET = 0x45fd80, 0x4dd480
LEFT_CALLS = {0x44663c: 0x174eec, 0x446664: 0x1751f8}   # a left station's character and Skell, by party entry
OVER_CALL, OVER_TARGET = 0x446e78, 0x166ec8             # the end of a session, told to a part of the world
CALLS = {UPDATE_CALL: UPDATE_TARGET, **LEFT_CALLS, OVER_CALL: OVER_TARGET}
HOOKS = {
    0x3bb5f0: 'if (rt_coop_start_host(c)) return;',
    0x3bbe90: 'if (rt_coop_start_join(c)) return;',
    0x4df2a0: 'if (rt_coop_start_config(c)) return;',
    0x3b5fbc: 'if (rt_coop_start_connection(c)) return;',
    0x1017e50: 'if (rt_coop_topic_allocator(c)) return;',
    0x1017ce0: 'if (rt_coop_topic_subscribe(c)) return;',
    0xbef940: 'if (rt_coop_topic_publish(c)) return;',
    0x43ebbc: 'if (rt_coop_player_read(c)) return;',
    0x4568d0: 'if (rt_coop_record_queue(c)) return;',
    0x12bae0: 'rt_coop_player_dressed(c);',
    0xffa4: 'rt_coop_save(c);',
    0x1f8254: 'if (rt_coop_member_free(c)) return;',
    0x128bc0: 'rt_coop_map_travel(c);',
    0x38fdc8: 'rt_coop_lift(c);',
    0x383e40: 'if (rt_coop_enemy_placement(c)) return;',
    0x384c60: 'if (rt_coop_enemy_spawn(c)) return;',
    0xfcc90: 'rt_coop_enemy_body(c);',
    0x384f70: 'rt_coop_enemy_placed(c);',
    0x43b77c: 'rt_coop_enemy_read(c);',
}
WORDS = {
    0x45fd50: 0xa9ba7bfd,     # stp x29, x30, [sp, #-0x60]!
    UPDATE_CALL: 0x9401f5c0,  # bl main+0x4dd480
    0x45fd84: 0xf9487a60,     # ldr x0, [x19, #0x10f0]
    0x44663c: 0x97f4ba2c,     # bl main+0x174eec
    0x446664: 0x97f4bae5,     # bl main+0x1751f8
    OVER_CALL: 0x97f48014,    # bl main+0x166ec8
    0x3bb5f0: 0xd10343ff,     # sub sp, sp, #0xd0
    0x3bbe90: 0xd10343ff,     # sub sp, sp, #0xd0
    0x4df2a0: 0xa9bf7bfd,     # stp x29, x30, [sp, #-0x10]!
    0x3b5fbc: 0xf9404000,     # ldr x0, [x0, #0x80]
    0x1017e50: 0xf9400008,    # ldr x8, [x0]
    0x1017ce0: 0xd10143ff,    # sub sp, sp, #0x50
    0xbef940: 0xd10403ff,     # sub sp, sp, #0x100
    0x43ebbc: 0xd100c3ff,     # sub sp, sp, #0x30
    0x4568d0: 0xa9bc7bfd,     # stp x29, x30, [sp, #-0x40]!
    0x12bae0: 0xd10303ff,     # sub sp, sp, #0xc0
    0xffa4: 0xd10583ff,       # sub sp, sp, #0x160
    0x1f8254: 0xa9bf7bfd,     # stp x29, x30, [sp, #-0x10]!
    0x128bc0: 0xd10283ff,     # sub sp, sp, #0xa0
    0x562bcc: 0x97ef17fd,     # bl main+0x128bc0: the map's fast travel, which returns to main+0x562bd0
    0x38fdc8: 0xfc1e0fe8,     # str d8, [sp, #-0x20]!
    0x383e40: 0xd10543ff,     # sub sp, sp, #0x150
    0x384c60: 0xd10283ff,     # sub sp, sp, #0xa0
    0xfcc90: 0xa9ba7bfd,      # stp x29, x30, [sp, #-0x60]!
    0x384f70: 0xb40014a0,     # cbz x0, ...
    0x43b77c: 0x3944a008,     # ldrb w8, [x0, #0x128]
}


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; a pinned build whose words differ is an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Co-op session: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Co-op session: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')


def call(mod, address, target):
    """C for the BL at address (to target), or None to emit the plain call."""
    site = address - mod.base
    if site not in CALLS:
        return None
    assert target == mod.base + CALLS[site]
    if site in LEFT_CALLS:
        return f'rt_coop_start_left(c); f_{target:x}(c);'
    if site == OVER_CALL:
        return f'if (!rt_coop_start_over(c)) f_{target:x}(c);'
    return f'f_{target:x}(c); rt_coop_controller_update(c, c->x[19]);'   # x19: the controller, kept by the callee


def validate_patches(table):
    """A patch at a hooked function's first instruction, or on the hooked call, would replace what the hook counts on."""
    for off in table.sites.get('main', {}):
        if off in HOOKS or off in CALLS:
            raise ValueError(f'Co-op session: patch at the hooked site main+{off:#x}')
