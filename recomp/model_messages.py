"""Verified XCX DE 2.0.0 site for the message queue of a character's model part (runtime/model_messages.c).

The part holds 100 messages. main+0x248b30 adds one: it takes the next free entry's number from the list at +0x20fc and
lowers the count of free entries (+0x2164), without a test for none. With none left the number comes from in front of
that list: first 0, the list's head, then bytes of the queue's own messages. The 44 bytes go to the entry of that number,
up to 255: behind the part, into another block of the game's heap. The part's own update (main+0x249250) hands the messages out, so the queue fills
only when a character gets more than 100 events between two updates. The entry hook keeps a full queue as it is. Another
build gets no hook.
"""

BUILD = 'ec4ed46bbc4a9ebbe7ce0af7a4a8ebbc09e5724a'
SHA256 = '0a9dbf1f3816dd0fab0a08883d538c74d9b9fd7d939cb29aaf0947d71a201026'

POST = 0x248b30
HOOKS = {POST: 'if (rt_model_message(c)) return;'}
WORDS = {POST: 0xb9a16408,       # ldrsw x8, [x0, #0x2164]: how many entries are free
         0x248b48: 0x5280058a,   # mov w10, #0x2c: the size of an entry
         0x248b4c: 0x386b6908}   # ldrb w8, [x8, x11]: the next free entry's number, read without a test


def verified(mod):
    """True for the pinned 2.0.0 main, False for any other module or build; a pinned build whose words differ is an error."""
    if mod.name != 'main' or mod.nso.build_id != BUILD:
        return False
    if mod.nso.source_sha256 != SHA256 or mod.base != 0x7000000000:
        raise ValueError('Model messages: build identity mismatch')
    for offset, word in WORDS.items():
        if mod.word(mod.base + offset) != word:
            raise ValueError(f'Model messages: instruction mismatch at main+{offset:#x}')
    return True


def entry(mod, address):
    return HOOKS.get(address - mod.base, '')


def validate_patches(table):
    """An instruction patch on the hooked function's first instruction would replace what the hook sits in front of."""
    for off in table.sites.get('main', {}):
        if off in HOOKS:
            raise ValueError(f'Model messages: patch at the hooked entry main+{off:#x}')
