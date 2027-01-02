// Made by make_api.py from tools/data/mod_calls.json: change it there.
// What a mod written in C and compiled to WebAssembly may ask the game for. EXPERIMENTAL: names and meanings can still change.
//
// The module exports a function for each thing it wants to hear, all void f(void): init, on_started, on_settings_changed,
// on_page_closed, on_enemy_defeated, on_save_loaded, on_zone_entered, on_fast_traveled, on_party_wiped, on_zone_moved,
// on_city_entered, on_chest_dropped, on_minus_held. The game calls them a moment after the event, as it does a Lua script's
// (docs/lua-mods.md).
//
// A module that draws exports uint32_t draw(uint32_t ms), called every frame while its box is up: 1 to stay up, 0 when there is nothing to
// show; the game then asks again when a value or setting of the mod changes, its script shows or shares something else or a save loads. A call whose
// line begins with "draw" is for draw alone, "script" for the handlers alone, and one that names no side for all but a module that decides. The
// sides have a memory each: only show and state, or share and shared, pass bytes across.
// Places are pixels of a 1280 x 720 picture from the box's top left corner; colors are 0xRRGGBBAA. At most 64 shapes a frame.
//
// A module with a page ("menu" in mod.json, docs/mod-screens.md) exports void screen_open(void), void screen_input(uint32_t down, uint32_t held)
// and void screen_draw(uint32_t ms), with a memory of their own that is new each time the page opens. "screen" calls are for these. Places are
// pixels of the 1280 x 720 page; at most 1024 shapes and 32 KB of text a frame, 512 bytes a text. The game draws the backdrop and reads the pad.
//
// A module that decides ("decide" in mod.json, docs/mod-choices.md) exports void f(void) for each question it answers: choose_squad, choose_player. The game
// asks in the middle of a frame and does what the answer says. "decide" calls are for these, and shared. It keeps nothing: every question finds the memory
// as the module's start left it, at most 256 KB, which can't grow. 10,000 steps a question.
//
// Each call has a limit of steps. A step is a loop turn or a function call, one more for every 32 lines of C in it; a call here is 32.
// Past it, or outside its memory, the mod is stopped. Memory: at most 1 MB, with a largest size declared.
#pragma once
#include <stdint.h>
#define MOD_EXPORT(name) __attribute__((export_name(#name), visibility("default"))) name
#define MOD_IMPORT(name) __attribute__((import_module("host"), import_name(#name)))
static inline uint32_t mod_length(const char *s) {
    uint32_t n = 0;
    while (s[n]) n++;
    return n;
}

// script: a line in the game's log, at most 256 bytes; 16 lines a run
MOD_IMPORT(log) void mod_log_n(const char *s, uint32_t len);
static inline void mod_log(const char *s) { mod_log_n(s, mod_length(s)); }
// script: 1 when this build has it: "game.enemy.defeated", "event.seq" (host.has in docs/lua-mods.md)
MOD_IMPORT(has) uint32_t has_n(const char *name, uint32_t len);
static inline uint32_t has(const char *name) { return has_n(name, mod_length(name)); }
// script: one of this build's limits: "steps_per_event", "memory", "event_queue"; 0 when it has no such one
MOD_IMPORT(limit) uint32_t limit_n(const char *name, uint32_t len);
static inline uint32_t limit(const char *name) { return limit_n(name, mod_length(name)); }
// script: a field of the event being handled; 0 when it has no such one
MOD_IMPORT(event_get) uint32_t event_get(uint32_t field);
// script: one of the mod's flags ("flags" in mod.json); 0 for a name that is not there, and in init and on_started
MOD_IMPORT(flag) uint32_t flag_n(const char *name, uint32_t len);
static inline uint32_t flag(const char *name) { return flag_n(name, mod_length(name)); }
// a value of the mod's rules ("logic", "values" in mod.json); 0 for a name that is not there, and in init and on_started
MOD_IMPORT(value) uint32_t value_n(const char *name, uint32_t len);
static inline uint32_t value(const char *name) { return value_n(name, mod_length(name)); }
// a setting of the mod's page: 1 or 0 for on or off, a choice's place in its list from 0, a number as it is
MOD_IMPORT(setting) uint32_t setting_n(const char *name, uint32_t len);
static inline uint32_t setting(const char *name) { return setting_n(name, mod_length(name)); }
// script: sets one of the mod's flags. As every action: 1 taken, 0 refused (the log says why), as all are in init and on_started
MOD_IMPORT(action_flag) uint32_t action_flag_n(const char *name, uint32_t len, uint32_t value);
static inline uint32_t action_flag(const char *name, uint32_t value) { return action_flag_n(name, mod_length(name), value); }
// script: gives the player an item: type 1 to 63 but not 27, id 1 to 8191, count 1 to 99
MOD_IMPORT(action_give) uint32_t action_give(uint32_t type, uint32_t id, uint32_t count);
// script: a line on a card at the left, 1 to 95 bytes, in the player's language
MOD_IMPORT(action_toast) uint32_t action_toast_n(const char *s, uint32_t len);
static inline uint32_t action_toast(const char *s) { return action_toast_n(s, mod_length(s)); }
// script: shows the mod's tutorial ("tutorial" in mod.json) when the field is free, once in a save; asking again does nothing
MOD_IMPORT(action_tutorial) uint32_t action_tutorial(void);
// draw, screen: ms, the clock draw(ms) runs on; compare by subtracting: it wraps; in screen_input that of the frame before
MOD_IMPORT(now) uint32_t now(void);
// draw: the family of the enemy the player has targeted, the number EVENT_FAMILY and event.family give; 0 for none, or one the game counts under no family
MOD_IMPORT(target) uint32_t target(void);
// draw: once: the size of the mod's box, at most 320 x 180
MOD_IMPORT(box) void box(uint32_t anchor, float w, float h);
// draw, screen: a slanted readout as the game's HUD has; slant: how far its top leans to the right, in pixels, at most w
MOD_IMPORT(panel) void panel(uint32_t style, float x, float y, float w, float h, float slant);
// draw, screen: four points, filled and outlined; a point given twice in a row makes a triangle; colors are 0xRRGGBBAA, the outline 0 to 8 wide (a page: 40)
MOD_IMPORT(quad) void quad(float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, uint32_t fill, uint32_t line, float width, uint32_t flags);
// draw, screen: at most 64 bytes in a box, size 6 to 60 (a page: 512 bytes, 6 to 120), angle in radians about x y; {name} in it is the mod's text of that name ("logic", "texts" in mod.json; a page: in its text files) in the player's language
MOD_IMPORT(text) void text_n(const char *s, uint32_t len, float x, float y, float size, float angle, uint32_t color, uint32_t flags);
static inline void text(const char *s, float x, float y, float size, float angle, uint32_t color, uint32_t flags) { text_n(s, mod_length(s), x, y, size, angle, color, flags); }
// draw, screen: filled to share, 0 to 1
MOD_IMPORT(bar) void bar(float x, float y, float w, float h, float share, uint32_t color);
// draw: the bytes the script gave last with show, into your memory: how many, never more than len
MOD_IMPORT(state) uint32_t state(void *to, uint32_t len);
// script: hands draw at most 256 bytes, which state gives it; more stops the script
MOD_IMPORT(show) void show(const void *from, uint32_t len);
// script, screen: a number the mod keeps with the player's save; none when it has no such key, and while no save is in play
MOD_IMPORT(store_get) uint32_t store_get_n(const char *key, uint32_t len, uint32_t none);
static inline uint32_t store_get(const char *key, uint32_t none) { return store_get_n(key, mod_length(key), none); }
// script, screen: keeps a number with the save: 1 done, 0 refused (the log says why). A key is 1 to 48 bytes of a-z 0-9 . _ - / and a mod has at most 2,048
MOD_IMPORT(store_set) uint32_t store_set_n(const char *key, uint32_t len, uint32_t value);
static inline uint32_t store_set(const char *key, uint32_t value) { return store_set_n(key, mod_length(key), value); }
// gives every part of the mod these bytes under a name, until other bytes, none (len 0) or a save load: 1 done, 0 refused. At most 8 names, as a key's, and 4,096 bytes each
MOD_IMPORT(share) uint32_t share_n(const char *name, uint32_t name_len, const void *from, uint32_t len);
static inline uint32_t share(const char *name, const void *from, uint32_t len) { return share_n(name, mod_length(name), from, len); }
// the bytes a part of the mod shared under that name, into your memory: how many, never more than len; 0 when there are none. A module that decides may ask this too
MOD_IMPORT(shared) uint32_t shared_n(const char *name, uint32_t name_len, void *to, uint32_t len);
static inline uint32_t shared(const char *name, void *to, uint32_t len) { return shared_n(name, mod_length(name), to, len); }
// script, screen: a fact about the party, an art or a class (PARTY and the others below) of that row; i is 0 where none is named. 0 when there is none. 96 steps
MOD_IMPORT(fact) uint32_t fact(uint32_t what, uint32_t row, uint32_t i);
// screen: a rectangle, filled and outlined
MOD_IMPORT(rect) void rect(float x, float y, float w, float h, uint32_t fill, uint32_t line, float width);
// screen: a line, at most 40 wide, as every line of a page
MOD_IMPORT(line) void line(float x0, float y0, float x1, float y1, uint32_t color, float width);
// screen: a circle about x y, filled and outlined
MOD_IMPORT(circle) void circle(float x, float y, float radius, uint32_t fill, uint32_t line, float width);
// screen: what follows is cut to this rectangle; a width of 0 ends that
MOD_IMPORT(clip) void clip(float x, float y, float w, float h);
// screen: a part of the game's look: PIECE_WINDOW and the others below
MOD_IMPORT(piece) void piece_n(uint32_t which, const char *title, uint32_t len, float x, float y, float w, float h);
static inline void piece(uint32_t which, const char *title, float x, float y, float w, float h) { piece_n(which, title, mod_length(title), x, y, w, h); }
// screen: one of the game's own pictures by name, as large as fits in the middle: art.12, class.7, pc.0 (a wide place cuts a portrait); one the game does not have leaves its place empty. A tint of 0xffffffff leaves it as it is
MOD_IMPORT(picture) void picture_n(const char *name, uint32_t len, float x, float y, float w, float h, uint32_t tint);
static inline void picture(const char *name, float x, float y, float w, float h, uint32_t tint) { picture_n(name, mod_length(name), x, y, w, h, tint); }
// screen: a text cut with ... to the width w: the width it took. Its flags are text's
MOD_IMPORT(text_fit) float text_fit_n(const char *s, uint32_t len, float x, float y, float size, float w, uint32_t color, uint32_t flags);
static inline float text_fit(const char *s, float x, float y, float size, float w, uint32_t color, uint32_t flags) { return text_fit_n(s, mod_length(s), x, y, size, w, color, flags); }
// screen: a text in lines at most w wide, line apart: the height it took. A color of 0 only measures
MOD_IMPORT(para) float para_n(const char *s, uint32_t len, float x, float y, float size, float w, float line, uint32_t color);
static inline float para(const char *s, float x, float y, float size, float w, float line, uint32_t color) { return para_n(s, mod_length(s), x, y, size, w, line, color); }
// screen: how wide a text is, its names filled in
MOD_IMPORT(text_width) float text_width_n(const char *s, uint32_t len, float size);
static inline float text_width(const char *s, float size) { return text_width_n(s, mod_length(s), size); }
// screen: where the player is, at the page's top left: "Intel > My page"
MOD_IMPORT(crumb) void crumb_n(const char *s, uint32_t len);
static inline void crumb(const char *s) { crumb_n(s, mod_length(s)); }
// screen: a button and what it does, in the bar at the foot, from the right; BUTTON_MINUS goes to the left
MOD_IMPORT(hint) void hint_n(uint32_t button, const char *word, uint32_t len);
static inline void hint(uint32_t button, const char *word) { hint_n(button, word, mod_length(word)); }
// screen: a line on a dark band across the page, as when the game refuses something
MOD_IMPORT(note) void note_n(const char *s, uint32_t len);
static inline void note(const char *s) { note_n(s, mod_length(s)); }
// screen: closes the page
MOD_IMPORT(screen_close) void screen_close(void);
// decide: which of its kind the question is about: choose_squad: the member's place in the party, 1 to 3; choose_player: 0
MOD_IMPORT(ask_key) uint32_t ask_key(void);
// decide: a block of the question into your memory: its size, 0 when there is none; larger than len: only len bytes of it came
MOD_IMPORT(ask_block) uint32_t ask_block(uint32_t which, void *to, uint32_t len);
// decide: the answer, in the form the question's header gives; the last one counts: 1, or 0 when it is empty or longer than the game takes
MOD_IMPORT(answer_block) uint32_t answer_block(const void *from, uint32_t len);
// decide: no answer: the next mod is asked, then the game decides. A question left without an answer is the same
MOD_IMPORT(pass) void pass(void);
// event_get's fields: which event of its kind this is, when it happened (ms, compare by subtracting); a defeat's row, family and kind; a zone and the one before; a chest's rank (1 gold, 2 silver, 3 bronze), with the row of the enemy that left it; own: 1, or 0 for a defeat the game doesn't count for this player in co-op (another player's, or nobody's), and on a game without the capability chest-events: name it in requires
enum { EVENT_SEQ = 0, EVENT_TIME = 1, EVENT_ROW = 2, EVENT_FAMILY = 3, EVENT_KIND = 4, EVENT_ZONE = 5, EVENT_FROM = 6, EVENT_RANK = 7, EVENT_OWN = 8 };
// box's anchor: under the mini-map, below the boxes of other mods
enum { UNDER_MINIMAP = 0 };
// panel's style
enum { PANEL_DARK = 0, PANEL_STARS = 1 };
// quad's flags: the outline is a line through the points, not closed
enum { OPEN = 1 };
// text's flags: x is the middle or the right end, y the middle; NUMERALS, in a box alone: the font of the game's own numbers
enum { CENTER = 1, RIGHT = 2, MIDDLE = 4, NUMERALS = 8 };
// piece's parts: a window and a popup with their title, the cursor, the cursor while something is moved, a check box, a checked one, a tick, a padlock, the button its title names ("{button.l}")
enum { PIECE_WINDOW = 0, PIECE_POPUP = 1, PIECE_CURSOR = 2, PIECE_GRAB = 3, PIECE_BOX = 4, PIECE_CHECKED = 5, PIECE_TICK = 6, PIECE_PADLOCK = 7, PIECE_BUTTON = 8 };
// hint's buttons; the last is left and right
enum { BUTTON_A = 0, BUTTON_B = 1, BUTTON_X = 2, BUTTON_Y = 3, BUTTON_L = 4, BUTTON_R = 5, BUTTON_PLUS = 6, BUTTON_MINUS = 7, BUTTON_SIDES = 8 };
// screen_input's bits; the left stick counts as the directions
enum { PAD_A = 1, PAD_B = 2, PAD_X = 4, PAD_Y = 8, PAD_L = 64, PAD_R = 128, PAD_PLUS = 1024, PAD_MINUS = 2048, PAD_LEFT = 4096, PAD_UP = 8192, PAD_RIGHT = 16384, PAD_DOWN = 32768 };
// fact's what. The character in place row of the party, or of all who joined, hired avatars left out (NOBODY past the last)
enum { PARTY = 0, ROSTER = 1, NOBODY = -1 };
// of the character row, 0 the player's own; WEAPON is the type worn, i 0 ranged or 1 melee; ART the learned art in place i, 0 past the last; ART_LEVEL of the art i, 0 not learned; PALETTE the art in slot i, 0 to 7
enum { PC_LEVEL = 2, PC_HEARTS = 3, PC_CLASS = 4, PC_RANK = 5, PC_WEAPON = 6, PC_ART = 7, PC_ART_LEVEL = 8, PC_PALETTE = 9 };
// of the art row; KIND 1 melee, 2 ranged, 3 debuff, 5 buff or healing, 6 aura, healing ones too (there is no 4); BUFF the status it puts on; WEAPON the type it needs, 0 when the game has no such art; POWER in percent and RECHARGE in 1/30 s at level i, 1 to 5
enum { ART_KIND = 10, ART_BUFF = 11, ART_ELEMENT = 12, ART_WEAPON = 13, ART_TP_COST = 14, ART_POWER = 15, ART_RECHARGE = 16 };
// of the class row; WEAPON the type it wears, i 0 ranged or 1 melee
enum { CLASS_TOP_RANK = 17, CLASS_WEAPON = 18 };
