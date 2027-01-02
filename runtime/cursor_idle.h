// When the mouse cursor over the game's window is hidden because the player is on a controller (input.c), free of SDL and
// Win32. This only hides the picture of the cursor: it takes no mouse and confines nothing, unlike the mouse camera's capture.
#ifndef CURSOR_IDLE_H
#define CURSOR_IDLE_H
#include <stdint.h>

enum { CURSOR_MOVE_PX = 4,               // a shorter way from where it rested is a bumped desk, not a hand on the mouse
       CURSOR_STICK = 20000,             // a stick or trigger this far is in use; above half, where some triggers start
       CURSOR_STICK_FREE = 10000,        // and let go below this: a worn one that rests near the limit wavers
       CURSOR_SETTLE_NS = 500000000,     // a controller that connects may read as untouched until its first report
       CURSOR_GRACE_NS = 500000000 };    // a held stick does not hide a cursor that is still moving

// 1 when this poll hides the cursor: the controller is in use and the mouse, last used at mouse_at (0 never), is still.
// Only the mouse and the keyboard show it again (input_cursor_used), so a controller put down leaves it hidden.
static inline int cursor_idle_hides(int pad_used, uint64_t now, uint64_t mouse_at) {
    return pad_used && (!mouse_at || now >= mouse_at + CURSOR_GRACE_NS);
}

typedef struct { uint32_t device; uint64_t since, works; } CursorPad;   // works: the inputs seen let go since it connected
// 1 while a button is held or one of the six axes (four of the sticks, then the two triggers) is past CURSOR_STICK. One
// that is so from the moment the controller connects counts only once it was let go: a worn stick, a stuck trigger or a
// pedal at its stop must not hide the cursor of a player on keyboard and mouse. device 0: no controller.
static inline int cursor_pad_used(CursorPad *p, uint32_t device, uint64_t now, uint32_t buttons, const int32_t axes[6]) {
    uint64_t held = buttons, free = (uint32_t)~buttons;
    for (int i = 0; i < 6; i++) {
        const int32_t away = axes[i] < 0 ? -axes[i] : axes[i];
        if (away > CURSOR_STICK) held |= 1ull << (32 + i);
        if (away < CURSOR_STICK_FREE) free |= 1ull << (32 + i);
    }
    if (device != p->device) p->device = device, p->since = now, p->works = 0;
    if (!device || now < p->since + CURSOR_SETTLE_NS) return 0;
    p->works |= free;
    return (held & p->works) != 0;
}

typedef struct { int known, x, y; } CursorRest;
// 1 when the cursor at x, y has moved away from where it rested. Windows also sends moves without any motion, such as
// when another window opens or closes.
static inline int cursor_rest_left(CursorRest *r, int x, int y) {
    const int dx = x - r->x, dy = y - r->y, known = r->known;
    if (known && dx < CURSOR_MOVE_PX && dx > -CURSOR_MOVE_PX && dy < CURSOR_MOVE_PX && dy > -CURSOR_MOVE_PX) return 0;
    r->known = 1; r->x = x; r->y = y;
    return known;
}
#endif
