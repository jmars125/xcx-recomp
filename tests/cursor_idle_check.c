// runtime/cursor_idle.h and the split screen's part in runtime/pad_choice.h (tests/cursor_idle_test.py).
#include "cursor_idle.h"
#include "pad_choice.h"

static int bad, checks;
static void is(const char *what, int got, int want) {
    checks++;
    if (got != want) printf("FAIL %s: %d, not %d\n", what, got, want), bad = 1;
}

int main(void) {
    const uint64_t s = 1000000000;
    is("nothing used yet: shown", cursor_idle_hides(0, 9 * s, 0), 0);
    is("controller, the mouse never moved", cursor_idle_hides(1, s / 10, 0), 1);
    is("controller, the mouse still for long", cursor_idle_hides(1, 9 * s, 2 * s), 1);
    is("controller, the mouse moving", cursor_idle_hides(1, 9 * s, 9 * s - s / 10), 0);
    is("the mouse moved after this poll began", cursor_idle_hides(1, 9 * s, 9 * s + 1), 0);

    CursorPad p = {0};
    int32_t ax[6] = {0};
    const int32_t rest[6] = {0};
    uint64_t t = 100 * s;
    is("no controller", cursor_pad_used(&p, 0, t, 0, ax), 0);
    is("connected a moment ago", cursor_pad_used(&p, 1, t, 0, ax), 0);
    is("a press right then", cursor_pad_used(&p, 1, t + s / 4, 1u << 3, ax), 0);
    t += s;
    is("pad at rest", cursor_pad_used(&p, 1, t, 0, ax), 0);
    ax[0] = 16384, ax[3] = -16384;
    is("drift", cursor_pad_used(&p, 1, t, 0, ax), 0);
    ax[3] = -32768;
    is("stick", cursor_pad_used(&p, 1, t, 0, ax), 1);
    is("stick still held", cursor_pad_used(&p, 1, t, 0, ax), 1);
    ax[3] = 0, ax[5] = 32767;
    is("trigger", cursor_pad_used(&p, 1, t, 0, ax), 1);
    ax[5] = 0;
    is("button", cursor_pad_used(&p, 1, t, 1u << 3, ax), 1);

    t += s;
    is("another controller, no report yet", cursor_pad_used(&p, 2, t, 0, rest), 0);
    ax[1] = 25000;
    is("its stick is worn", cursor_pad_used(&p, 2, t + s / 100, 0, ax), 0);
    t += s;
    is("worn: later too", cursor_pad_used(&p, 2, t, 0, ax), 0);
    ax[1] = 19900;
    is("worn: wavers below the limit", cursor_pad_used(&p, 2, t, 0, ax), 0);
    ax[1] = 20100;
    is("worn: and above it", cursor_pad_used(&p, 2, t, 0, ax), 0);
    is("worn: its buttons count", cursor_pad_used(&p, 2, t, 1u << 31, ax), 1);
    is("let go", cursor_pad_used(&p, 2, t, 0, rest), 0);
    is("pushed after that", cursor_pad_used(&p, 2, t, 0, ax), 1);
    is("unplugged", cursor_pad_used(&p, 0, t, 0, rest), 0);
    is("back with a button held", cursor_pad_used(&p, 2, t, 1u << 3, rest), 0);
    t += s;
    is("held all along", cursor_pad_used(&p, 2, t, 1u << 3, rest), 0);
    is("let go and", cursor_pad_used(&p, 2, t, 0, rest), 0);
    is("pressed again", cursor_pad_used(&p, 2, t, 1u << 3, rest), 1);

    CursorRest r = {0};
    is("first position known", cursor_rest_left(&r, 500, 500), 0);
    is("a move without motion", cursor_rest_left(&r, 500, 500), 0);
    is("a bump", cursor_rest_left(&r, 502, 498), 0);
    is("a slow move adds up", cursor_rest_left(&r, 504, 498), 1);
    is("rests there now", cursor_rest_left(&r, 503, 499), 0);
    is("up and left", cursor_rest_left(&r, 499, 490), 1);

    const char *pad_a = "045e0b13 XInput#0", *pad_b = "045e0b13 XInput#1";
    is("split: beside the keyboard's player", pad_choice_gives_focus(pad_a, PAD_CHOICE_KEYBOARD), 1);
    is("split: two controllers", pad_choice_gives_focus(pad_a, pad_b), 0);
    is("one game", pad_choice_gives_focus("", ""), 0);
    if (!bad) printf("cursor idle: %d checks ok\n", checks);
    return bad;
}
