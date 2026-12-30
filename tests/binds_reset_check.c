// The per-device resets of the menu's remapping rows (runtime/input_map.c input_map_reset_keys, input_map_reset_pads):
// each puts its own device's bindings back and leaves the other's, in the tables and in the bind_ lines xcx.ini gets.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "input.h"
#include "input_map.h"

static const char *set_key, *set_value, *set_layout;   // the one setting that is set, and XCX_KEY_LAYOUT
static char set_lines[ACTION_COUNT][256];              // every action's bind line, when lines_set
static int lines_set;
const char *cfg_get(const char *key) {
    if (!strcmp(key, "XCX_KEY_LAYOUT")) return set_layout;
    if (lines_set && !strncmp(key, "XCX_BIND_", 9))
        for (int a = 0; a < ACTION_COUNT; a++)
            if (!strcmp(key + 9, input_action_name(a))) return set_lines[a];
    return set_key && !strcmp(key, set_key) ? set_value : NULL;
}
void rt_log(const char *fmt, ...) { (void)fmt; }

static int fails;
static void line_is(const InputMap *m, int action, const char *want, const char *what) {
    char got[256];
    input_map_line(m, action, got, sizeof got);
    if (!strcmp(got, want)) return;
    fails++;
    printf("%s: the line is '%s', expected '%s'\n", what, got, want);
}

static void ok(int cond, const char *what) {
    if (cond) return;
    fails++;
    printf("failed: %s\n", what);
}

// The screenshot: a key and a gamepad button like any other, which the game never sees.
static void screenshot(void) {
    uint8_t k[8], p[8], keys[KEY_COUNT] = {0}, pads[PAD_COUNT] = {0};
    input_map_reset();
    InputMap m = input_map;
    line_is(&m, B_SCREENSHOT, "", "screenshot at its default");
    ok(input_map_keys_of(&m, B_SCREENSHOT, k, 8) == 1 && k[0] == KEY_F12, "F12 is the screenshot's key");
    ok(!input_map_pads_of(&m, B_SCREENSHOT, PAD_LAYOUT_XBOX, p, 8), "no gamepad button is");

    ok(input_map_set_pad(&m, B_SCREENSHOT, PAD_LAYOUT_XBOX, PAD_SHARE) == -1, "Share is taken from no one");
    line_is(&m, B_SCREENSHOT, "key:default, pad:default, pad:share", "screenshot on Share");
    line_is(&m, B_A, "", "the face buttons keep following the layout");
    InputMap back = m;
    input_map_set_pad(&back, B_SCREENSHOT, PAD_LAYOUT_XBOX, PAD_NONE);
    line_is(&back, B_SCREENSHOT, "", "screenshot's button cleared");
    input_map_reset_pads(&m);
    line_is(&m, B_SCREENSHOT, "", "pads reset, screenshot");

    ok(input_map_set_pad(&m, B_SCREENSHOT, PAD_LAYOUT_XBOX, PAD_LSTICK) == B_STICK_L, "the left stick's click is taken");
    ok(!input_map_pads_of(&m, B_STICK_L, PAD_LAYOUT_XBOX, p, 8) && !input_map_pads_of(&m, B_STICK_L, PAD_LAYOUT_NINTENDO, p, 8),
       "and its action has none left, in either layout");
    line_is(&m, B_A, "", "the face buttons still follow the layout");
    ok(input_map_set_pad(&m, B_SCREENSHOT, PAD_LAYOUT_XBOX, PAD_SOUTH) == B_A, "a face button is taken");
    ok(input_map_pads_of(&m, B_A, PAD_LAYOUT_NINTENDO, p, 8) == 1 && p[0] == PAD_LSTICK, "A gets the old one, in both layouts");

    static const int needed[] = {PAD_SOUTH, PAD_EAST, PAD_START, PAD_BACK};   // A, B, Plus and Minus
    for (int i = 0; i < 4; i++) {
        InputMap n = input_map, was = n;
        ok(input_map_set_pad(&n, B_SCREENSHOT, PAD_LAYOUT_XBOX, needed[i]) == INPUT_PAD_NEEDED && !memcmp(&n, &was, sizeof n),
           "a button our menu needs is not taken when there is none to give back");
    }

    m = input_map;
    input_map_set_pad(&m, B_X, PAD_LAYOUT_XBOX, PAD_NONE);
    ok(input_map_set_pad(&m, B_X, PAD_LAYOUT_XBOX, PAD_SOUTH) == B_A, "a game button without one still takes any");
    input_map_bind("A", "pad:default, pad:south");
    m = input_map;
    ok(input_map_set_pad(&m, B_SCREENSHOT, PAD_LAYOUT_XBOX, PAD_SOUTH) == INPUT_PAD_NEEDED, "one button named twice is one");
    input_map_reset();
    input_map_bind("SCREENSHOT", "pad:south");
    m = input_map;
    ok(input_map_set_pad(&m, B_SCREENSHOT, PAD_LAYOUT_XBOX, PAD_SOUTH) == INPUT_PAD_NEEDED, "nor when a line gave it to both");
    input_map_reset();

    ok(input_map_bind("SCREENSHOT", "key:p, pad:share"), "a screenshot line");
    keys[KEY_P] = pads[PAD_SHARE] = 1;
    ok(!input_map_buttons(keys) && !input_map_pad_buttons(pads, PAD_LAYOUT_XBOX), "the game sees neither press");

    set_key = "XCX_BIND_A", set_value = "key:f12, pad:default";
    input_map_configure();
    ok(!input_map_keys_of(&input_map, B_SCREENSHOT, k, 8), "a button bound to F12 keeps it from the screenshot");
    set_key = "XCX_BIND_SCREENSHOT", set_value = "key:e";
    input_map_configure();
    ok(input_map_keys_of(&input_map, B_SCREENSHOT, k, 8) == 1 && k[0] == KEY_E, "its own line stands");
    set_key = NULL;
    input_map_configure();
}

static int layout_for(const char *key, const char *value) {
    set_key = key, set_value = value;
    input_map_configure();
    return input_map.key_layout;
}

static int has(int action, int key) {
    uint8_t k[INPUT_BINDING_MAX];
    int n = input_map_keys_of(&input_map, action, k, INPUT_BINDING_MAX), hit = 0;
    for (int i = 0; i < n; i++) hit |= k[i] == key;
    return hit;
}

// The key layout: which one the settings pick, and what a line does to the other buttons' default keys.
static void key_layouts(void) {
    enum { X = KEY_LAYOUT_XCX, C = KEY_LAYOUT_CLASSIC };
    ok(layout_for(NULL, NULL) == X && has(B_ZR, KEY_SPACE) && has(B_A, KEY_MOUSE_L), "nothing set: the XCX keys");
    for (int l = 0; l < KEY_LAYOUT_COUNT; l++) {   // no key presses two buttons
        set_layout = input_key_layout_name(l);
        ok(layout_for(NULL, NULL) == l, "a named layout");
        for (int i = 0; i < input_map.nkeys; i++)
            for (int j = 0; j < i; j++) ok(input_map.keys[i].key != input_map.keys[j].key, "a default key is on one button");
        for (int a = 0; a < ACTION_COUNT; a++) line_is(&input_map, a, "", "the layout's own keys need no line");
    }
    set_layout = NULL;
    ok(layout_for("XCX_BIND_A", "key:g, pad:default") == C && has(B_X, KEY_SPACE), "a changed key: the classic keys");
    ok(layout_for("XCX_BIND_LCLICK", "pad:default") == C, "a cleared key is a changed one");
    ok(layout_for("XCX_BIND_LSTICK_UP", "none") == C, "and so is a stick direction's");
    ok(layout_for("XCX_BIND_A", "key:default, key:g") == C, "a key beside the defaults too");
    ok(layout_for("XCX_BIND_A", "key:default, pad:south") == X, "a changed controller button is not");
    ok(layout_for("XCX_BIND_A", "nonsense, key:nokey") == X, "nor a line without a valid entry");
    ok(layout_for("XCX_BIND_SCREENSHOT", "key:f9") == X, "nor the screenshot's own key");
    ok(layout_for("XCX_BIND_LSTICK_UP", "pad:south") == X, "nor a controller button on a stick direction, which is no valid entry");
    set_layout = "auto";
    ok(layout_for("XCX_BIND_A", "key:g") == C, "auto is as unset");

    ok(layout_for("XCX_BIND_A", "key:f") == C && has(B_A, KEY_F) && has(B_ZR, KEY_F), "classic: both buttons, as ever");
    set_layout = "xcx";
    ok(layout_for("XCX_BIND_A", "key:f") == X && has(B_A, KEY_F) && !has(B_X, KEY_F) && has(B_X, KEY_MOUSE_M),
       "xcx: the line takes F from X, which keeps its other key");
    ok(layout_for("XCX_BIND_A", "key:default, key:g") == X && has(B_A, KEY_E) && !has(B_STICK_R, KEY_G), "key:default: this layout's");
    set_layout = "Classic";
    layout_for(NULL, NULL);
    InputMap m = input_map;
    input_map_set_key(&m, B_X, 0, KEY_J);
    line_is(&m, B_X, "key:j, pad:default", "a classic edit");
    input_map_reset_keys(&m);
    ok(!memcmp(m.keys, input_map.keys, (size_t)m.nkeys * sizeof *m.keys) && m.nkeys == input_map.nkeys, "reset: the classic keys");
    set_layout = NULL;
    layout_for(NULL, NULL);
}

static void write_lines(const InputMap *m) {
    for (int a = 0; a < ACTION_COUNT; a++) input_map_line(m, a, set_lines[a], sizeof set_lines[a]);
}

// Lines that name the classic keys, as xcx.ini.example had them for swapped face buttons. After an edit of a controller
// button they say key:default, so only the layout written with them (input_key_layout_to_write) keeps the keys.
static void lines_of_several_buttons(void) {
    static const struct { int action; const char *line; } old[] = {
        {B_A, "pad:south, key:E"}, {B_B, "pad:east, key:lshift"}, {B_X, "pad:west, key:space"}, {B_Y, "pad:north, key:mouse_l"}};
    lines_set = 1;
    for (int i = 0; i < 4; i++) snprintf(set_lines[old[i].action], sizeof set_lines[0], "%s", old[i].line);
    ok(layout_for(NULL, NULL) == KEY_LAYOUT_CLASSIC && input_bind_lines_change_keys(), "old lines with keys: classic");
    InputMap m = input_map;
    input_map_set_pad(&m, B_L, PAD_LAYOUT_XBOX, PAD_R);
    const char *pinned = input_key_layout_to_write(&m);
    write_lines(&m);
    ok(pinned && !strcmp(pinned, "classic"), "the layout in use is written with the lines");
    ok(!strcmp(set_lines[B_A], "key:default, pad:south"), "the line written after a controller edit");
    ok(!input_bind_lines_change_keys(), "no line names a key any more");
    set_layout = pinned;
    ok(layout_for(NULL, NULL) == KEY_LAYOUT_CLASSIC && has(B_X, KEY_SPACE) && has(B_ZR, KEY_F), "the layout written with them stays");
    ok(!input_key_layout_to_write(&input_map), "a layout that is named is not written again");

    // two buttons with a line each: a default key asked for by one stays on it beside the other's
    memset(set_lines, 0, sizeof set_lines);
    snprintf(set_lines[B_A], sizeof set_lines[0], "pad:south, key:default");
    snprintf(set_lines[B_X], sizeof set_lines[0], "key:mouse_l");
    set_layout = "xcx";
    ok(layout_for(NULL, NULL) == KEY_LAYOUT_XCX && has(B_A, KEY_MOUSE_L) && has(B_X, KEY_MOUSE_L), "each line gets the keys it names");

    // the order of a player's keys: the prompts show the first
    memset(set_lines, 0, sizeof set_lines);
    snprintf(set_lines[B_ZR], sizeof set_lines[0], "key:x, key:space, pad:default");
    layout_for(NULL, NULL);
    line_is(&input_map, B_ZR, "key:x, key:space, pad:default", "the defaults in another order");
    memset(set_lines, 0, sizeof set_lines);
    lines_set = 0;
    set_layout = NULL;
    layout_for(NULL, NULL);
}

int main(void) {
    key_layouts();
    lines_of_several_buttons();
    screenshot();
    input_map_reset();
    InputMap m = input_map;
    line_is(&m, B_Y, "", "untouched");
    input_map_set_key(&m, B_Y, 0, KEY_G);
    input_map_set_pad(&m, B_L, PAD_LAYOUT_XBOX, PAD_R);   // L and R swap; the face buttons turn physical (Y: north)
    line_is(&m, B_Y, "key:g, key:m, pad:north", "remapped key");
    InputMap keys = m, pads = m;
    input_map_reset_keys(&keys);
    line_is(&keys, B_L, "key:default, pad:r", "keys reset, pad kept");
    line_is(&keys, B_R, "key:default, pad:l", "keys reset, swapped pad kept");
    input_map_reset_pads(&pads);
    line_is(&pads, B_Y, "key:g, key:m, pad:default", "pads reset, key kept");
    line_is(&pads, B_L, "", "pads reset");
    line_is(&pads, B_R, "", "pads reset, swapped");
    input_map_reset_keys(&pads);
    line_is(&pads, B_Y, "", "both reset");

    // a button beside the layout's own one stays that when the keys are reset, in both layouts
    input_map_bind("Y", "key:g, pad:default, pad:l");
    keys = input_map;
    input_map_reset_keys(&keys);
    line_is(&keys, B_Y, "key:default, pad:default, pad:l", "keys reset, a second button kept beside the default");
    // east is A's default in one layout and south in the other; the line read again gives the same map
    input_map_bind("A", "key:g, pad:default, pad:east");
    keys = input_map;
    input_map_reset_keys(&keys);
    line_is(&keys, B_A, "key:default, pad:default, pad:east", "keys reset, one layout's own button beside the default");
    input_map_bind("A", "key:default, pad:default, pad:east");
    line_is(&input_map, B_A, "key:default, pad:default, pad:east", "read again");
    printf("%s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
