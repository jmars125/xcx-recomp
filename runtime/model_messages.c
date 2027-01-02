// A character's model part never writes behind its message queue (XCX DE 2.0.0; recomp/model_messages.py adds the hook
// for that build alone).
//
// The queue has 100 entries of 44 bytes at +0xfa0 of the part (entry 0 is the list's head, the numbers of the previous
// and the next entry are at +0x2a and +0x29 of each), the count of free ones at +0x2164 and of waiting ones at +0x2168.
// main+0x248b30(part, message) adds one without a test for a full queue; what it writes then is described in
// recomp/model_messages.py. A co-op session reached that: see rt_coop_behaviour_event in coop_players.c.
//
// With no entry free, a message of the kind of the newest one that waits takes that one's place: in the case above
// (127 times the same stop) it is the later word on the same thing. For a kind whose messages name different things one
// of them is lost, as it is when a message of another kind is dropped. A message is its kind (the word at 0) and 36 more
// bytes. Cost: a call and a load for each message.

#include <stdint.h>
#include <string.h>

#include "host.h"

#define ENTRIES_AT 0xfa0
#define ENTRY_SIZE 0x2c
#define MESSAGE_SIZE 0x28
#define ENTRIES 100
#define NEWEST_AT 0xfca     // the head's "previous"
#define FREE_AT 0x2164
#define LOGGED 8            // of each of the two kinds of line

int rt_model_message(Cpu *c) {
    uint8_t *part = (uint8_t *)(uintptr_t)c->x[0];
    if (*(const int32_t *)(part + FREE_AT) > 0) return 0;
    const void *message = (const void *)(uintptr_t)c->x[1];
    uint8_t *newest = part + ENTRIES_AT + ENTRY_SIZE * (size_t)part[NEWEST_AT];
    int same = part[NEWEST_AT] && part[NEWEST_AT] <= ENTRIES && !memcmp(newest, message, 4);
    if (same) memcpy(newest, message, MESSAGE_SIZE);
    static uint32_t full[2];     // the dropped ones are counted apart, so that the replaced ones can't use up their lines
    if (__atomic_fetch_add(&full[same], 1, __ATOMIC_RELAXED) < LOGGED)
        rt_log("model messages: a character's queue is full: message %u %s", *(const uint32_t *)message,
               same ? "takes the place of the newest" : "is dropped");
    return 1;
}
