// runtime/creator_modify.c on a made-up creator UI object, category list and slider (tests/creator_modify_check.py): the
// Modify row, the window's rows and buttons, a list of 8 rows, and the values an answered "discard" question puts back.
// Guest addresses are host addresses; the game functions the code calls are answered here by address.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

#include "avatar_hair.h"
#include "creator_fit.h"
#include "creator_layout.h"
#include "creator_modify.h"
#include "creator_ui.h"
#include "host.h"
#include "mod_state.h"
#include "romfs_mods.h"
#include "test_hooks.h"
#include "ui_text.h"

#define MAIN_BASE 0x7000000000ull
#define A(p) ((uint64_t)(uintptr_t)(p))
static int failures;
#define CHECK(cond, ...) do { if (!(cond)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// ---- the rest of the runtime
int g_test_hooks;
void rt_log(const char *fmt, ...) { (void)fmt; }
void *mem_kernel_alloc(uint64_t size, uint64_t align) { (void)align; return calloc(1, size); }
static int hooks_built = 1, layout_ours = 1, fit_works = 1;
int avatar_beard_hooks_built(void) { return hooks_built; }
static int (*wanted_when)(void);
void creator_layout_want_when(int (*asked)(void)) { wanted_when = asked; }
static int feature = 1, all_rows = 1;
int mod_state_feature(const char *f, char *owner, size_t cap) { return !strcmp(f, AVATAR_HAIR_FEATURE) && !owner && !cap && feature; }
int avatar_hair_all_rows(void) { return all_rows; }
int creator_layout_file(const char *file, char *out, size_t cap) { return !strcmp(file, CREATOR_LAYOUT_KEY) && !out && !cap && layout_ours; }
int avatar_hair_fit_on(void) { return fit_works; }
static uint32_t worn_face = 0, worn_item = 100;
int avatar_hair_worn(uint32_t *face, uint32_t *res) { *face = worn_face, *res = worn_item; return worn_item != 0; }
const char *ui_text(UiTextId id) {
    static char s[8];
    snprintf(s, sizeof s, "T%d", (int)(id - UI_CREATOR_MODIFY));
    return s;
}

static struct { uint32_t face, item; CreatorFit v; } fits[4];
static int refuses;   // creator_fit_put refuses, as with a file of another version
static const CreatorFit plain = {100, 0, 0, 0, 0};
int creator_fit_get(uint32_t face, uint32_t item, CreatorFit *out) {
    for (int i = 0; i < 4; i++)
        if (fits[i].item == item && fits[i].face == face) { *out = fits[i].v; return 1; }
    *out = plain;
    return 0;
}
int creator_fit_put(uint32_t face, uint32_t item, CreatorFit v) {
    if (refuses) return 0;
    int at = -1;
    for (int i = 0; i < 4; i++)
        if (fits[i].item == item && fits[i].face == face) at = i;
    for (int i = 0; i < 4 && at < 0; i++)
        if (!fits[i].item) at = i;
    fits[at].face = face, fits[at].item = item, fits[at].v = v;
    return 1;
}
static CreatorFit fit(void) { CreatorFit v; creator_fit_get(worn_face, worn_item, &v); return v; }
static int fit_is(int size, int x, int y, int z, int tilt) {
    CreatorFit v = fit(), w = {(int16_t)size, (int16_t)x, (int16_t)y, (int16_t)z, (int16_t)tilt};
    return !memcmp(&v, &w, sizeof v);
}

// ---- the game
static _Alignas(16) uint8_t ui[0x3000], cats[0x1000], slider[0x100], items[8 * 36], events[16 * 4];
static uint64_t slider_vt[8], row_vt[1];
static Cpu cpu;
static int game_rows = 5;        // the tab's rows without ours
static int has_pane8 = 1;
static uint32_t grid_kind, last_sound, number;
static float bar;
static int row8_drawn, row8_alive, builds;
static uint32_t row8_kind;
static char label[8], text[8][16];

static void put16(uint8_t *at, uint16_t v) { memcpy(at, &v, 2); }
static void put32(uint8_t *at, uint32_t v) { memcpy(at, &v, 4); }
static void put64(uint8_t *at, uint64_t v) { memcpy(at, &v, 8); }
static uint32_t get32(const uint8_t *at) { uint32_t v; memcpy(&v, at, 4); return v; }
static uint64_t get64(const uint8_t *at) { uint64_t v; memcpy(&v, at, 8); return v; }
static int count(void) { return (int)((get64(cats + CREATOR_LIST_ITEMS + 8) - get64(cats + CREATOR_LIST_ITEMS)) / 36); }
static uint32_t kind_at(int row) { return LD16(get64(cats + CREATOR_LIST_ITEMS) + (uint64_t)row * 36 + CREATOR_ITEM_KIND); }
static uint32_t cursor(void) { return get32(ui + CREATOR_UI_CATEGORY); }

static void draw(uint64_t w, int row) {   // main+0x5ad610 as far as our two hooks in it go
    uint64_t item = LD64(w + CREATOR_LIST_ITEMS) + (uint64_t)row * 36;
    CHECK(LD16(item) != 0, "row %d has no message, so the drawer would skip its label", row);
    snprintf(text[row], sizeof text[row], "game");
    static uint64_t handle[8][2];
    handle[row][0] = (uint64_t)row + 1;
    creator_modify_label(&cpu, item, A(handle[row]));
    if (row == 7) row8_drawn = 1, row8_kind = LD16(item + CREATOR_ITEM_KIND);
}
static void lay(uint32_t row) {   // main+0x5ad99c
    snprintf(label, sizeof label, "lay05");
    row8_drawn = 0;
    put32(cats + 0xc, row);
    for (int i = 0; i < count(); i++) cats[0x1c0 + 56 * i + 0x35] = 1, draw(A(cats), i);
}
static void build(void) {   // main+0x76d7b0
    static const uint16_t kinds[] = {6, 7, 8, 9, 10, 11, 12};
    builds++;
    memset(items, 0, sizeof items);
    for (int i = 0; i < game_rows; i++) {
        put16(items + 36 * i, (uint16_t)(0x5f5 + i));
        put32(items + 36 * i + 4, 40u + (uint32_t)i);
        put16(items + 36 * i + CREATOR_ITEM_KIND, game_rows == 7 ? kinds[i] : game_rows == 6 ? (uint16_t[]){6, 7, 9, 10, 11, 12}[i] : (uint16_t[]){6, 7, 10, 11, 12}[i]);
    }
    put64(cats + CREATOR_LIST_ITEMS, A(items)), put64(cats + CREATOR_LIST_ITEMS + 8, A(items) + 36u * (uint64_t)game_rows);
    put64(cats + CREATOR_LIST_ITEMS + 16, A(items) + sizeof items);
    uint32_t row = (uint32_t)creator_modify_rows(A(ui), cursor());
    lay(row);
    creator_modify_laid(&cpu, A(ui));
}

uint64_t rt_call(Cpu *c, uint64_t fn, int n, ...) {
    uint64_t a[8] = {0};
    va_list va;
    va_start(va, n);
    for (int i = 0; i < n; i++) a[i] = va_arg(va, uint64_t);
    va_end(va);
    uint64_t out = c->x[8];
    for (int i = 0; i < 19; i++) c->x[i] = 0xdead;   // what a call may change
    switch (fn - MAIN_BASE) {
    case 0x76d7b0: build(); break;
    case 0x5ad99c: lay((uint32_t)a[1]); break;
    case 0x5f0f50: for (int i = 0; i < count(); i++) cats[0x1c0 + 56 * i + 0x35] = 1, draw(a[0], i); break;
    case 0x5f17f0: if (cats[0x1c0 + 56 * a[1] + 0x35]) put32(cats + 0xc, (uint32_t)a[1]); break;
    case 0x5ad610: draw(a[0], (int)a[1]); break;
    case 0x5a82d0: ST64(a[0], A(row_vt)); row8_alive++; break;
    case 0x76dd90: grid_kind = (uint32_t)a[1]; break;
    case 0x55f050: ST64(out, a[0] == A(cats) + 0x4c0 && !has_pane8 ? 0 : 0x100); break;
    case 0x55f1bc: return 0x200;
    case 0x55f8d4: snprintf(label, sizeof label, "%s", (char *)(uintptr_t)a[1]); break;
    case 0x55f448: snprintf(text[LD64(a[0]) - 1], sizeof text[0], "%s", (char *)(uintptr_t)a[2]); break;
    case 0x55ee9c: case 0x55f03c: case 0x637784: case 0x637a04: case 0x637a64: break;
    case 0x5adc50: memcpy(&bar, &c->v[0], 4); break;
    case 0x5adca0: number = (uint32_t)a[1]; break;
    case 0x40bc48: CHECK(a[0] == 0x5005, "the sound goes to the sound manager"); last_sound = (uint32_t)a[1]; break;
    case 0x111: return 0;          // the slider's own open and close
    case 0x222: row8_alive--; break;
    case 0x333: break;             // the call of the slider's last animation is destroyed
    default: CHECK(0, "main+%#llx is called", (unsigned long long)(fn - MAIN_BASE));
    }
    return 0;
}

// The directions as the game's list takes them (main+0x5f1f2c): Up and Down go round, Left and Right take the first and the
// last row. A row that is off is passed over; where there is none beyond it the cursor stays. Then the update's other half.
enum { GO_UP, GO_DOWN, GO_FIRST, GO_LAST };
static void game_move(int go) {
    int n = count(), was = (int)get32(cats + 0xc), up = go == GO_UP || go == GO_LAST;
    int at = go == GO_FIRST ? 0 : go == GO_LAST ? n - 1 : (was + (up ? n - 1 : 1)) % n;
    while (at >= 0 && at < n && !cats[0x1c0 + 56 * at + 0x35]) at += up ? -1 : 1;
    if (at >= 0 && at < n) put32(cats + 0xc, (uint32_t)at);
    put32(ui + CREATOR_UI_CATEGORY, get32(cats + 0xc));
    for (int i = 0; i < count(); i++) draw(A(cats), i);
    grid_kind = kind_at((int)cursor());
}
static uint32_t left[16];   // the events the game got to see
static int lefts;
static void press_all(const uint32_t *ev, int n) {
    memcpy(events, ev, (size_t)n * 4);
    put64(ui + 0x30, A(events)), put64(ui + 0x38, A(events) + 4u * (uint64_t)n);
    for (int i = 0; i < 31; i++) cpu.x[i] = 0x1000u + (uint64_t)i;
    cpu.x[0] = A(ui);
    Cpu was = cpu;
    creator_modify_tick(&cpu);
    creator_modify_events(&cpu);
    CHECK(!memcmp(was.x, cpu.x, sizeof was.x) && !memcmp(was.v, cpu.v, sizeof was.v), "the hooks give every register back");
    lefts = (int)((get64(ui + 0x38) - A(events)) / 4);
    memcpy(left, events, (size_t)lefts * 4);
    for (int i = 0; i < lefts; i++) {
        if (left[i] == 0x1000 || left[i] == 0x1000000) game_move(GO_UP);
        if (left[i] == 0x4000 || left[i] == 0x4000000) game_move(GO_DOWN);
        if (left[i] == 0x8000 || left[i] == 0x8000000) game_move(GO_FIRST);
        if (left[i] == 0x2000 || left[i] == 0x2000000) game_move(GO_LAST);
    }
    put64(ui + 0x38, A(events));
    cpu.x[0] = A(ui);
    creator_modify_tick(&cpu);
}
static int press(uint32_t ev) { press_all(&ev, 1); return lefts == 0; }   // 1: ours
enum { B = 2, OK = 4, X = 8, L = 0x10, UP = 0x1000, RIGHT = 0x2000, DOWN = 0x4000, LEFT = 0x8000, STICK = 0x10000 };

static void enter_tab(int rows) {
    game_rows = rows;
    put16(ui + CREATOR_UI_TAB, CREATOR_TAB_HAIR);
    put32(ui + CREATOR_UI_STATE, 0xb), put32(ui + CREATOR_UI_CATEGORY, 0);
    build();
    put32(ui + CREATOR_UI_STATE, 0);
    grid_kind = kind_at(0);
}
static void visit(void) {
    memset(fits, 0, sizeof fits);
    refuses = 0, worn_item = 100;
    creator_modify_new();
}
static int slider_open(void) { return slider[0x19]; }

static void check_row(void) {
    visit();
    enter_tab(5);
    CHECK(count() == 6 && kind_at(5) == CREATOR_KIND_MODIFY && !strcmp(text[5], "T0") && !strcmp(label, "lay05"), "Modify is the sixth of 6 rows (%d, %s)", count(), text[5]);
    CHECK(get32(items + 36 * 5 + 4) == 40, "and has the Style row's picture");
    CHECK(!strcmp(text[4], "game"), "the game's rows keep their text");
    CHECK(creator_modify_picture(CREATOR_KIND_MODIFY) == CREATOR_KIND_MODIFY && creator_modify_picture(6) == 6 && creator_modify_picture(CREATOR_KIND_VALUE) == 0xc &&
              creator_modify_picture(CREATOR_KIND_BLANK) == 0xc, "only the window's rows have no picture");
    CHECK(!press(OK) && !press(B) && !press(LEFT) && !press(RIGHT), "on another row the buttons are the game's");
    layout_ours = 0;
    enter_tab(5);
    CHECK(count() == 5, "no Modify row beside a mod's layout");
    layout_ours = 1, fit_works = 0;
    enter_tab(5);
    CHECK(count() == 5, "no Modify row with XCX_HAIR_FIT=0");
    fit_works = 1, all_rows = 0;
    enter_tab(5);
    CHECK(count() == 5, "no Modify row in a creator opened without the hairstyles mod");
    enter_tab(7);
    CHECK(count() == 7 && !row8_drawn && !strcmp(label, "lay05"), "nor beside facial hair rows, and the list is the game's 7 rows");
    all_rows = 1;
    put32(ui + CREATOR_UI_FACE, 14);
    enter_tab(5);
    CHECK(count() == 5, "no Modify row on a face that is no base face");
    put32(ui + CREATOR_UI_FACE, 0);
    creator_modify_init();
    CHECK(wanted_when && wanted_when(), "a build with the hooks asks for the 8-row list while the mod is on");
    feature = 0;
    CHECK(wanted_when && !wanted_when(), "and not while it is off");
    feature = 1, wanted_when = NULL, hooks_built = 0;
    creator_modify_init();
    CHECK(!wanted_when, "one without them does not");
}

static void to_modify(void) {
    while (creator_ui_kind(A(ui)) != CREATOR_KIND_MODIFY) press(DOWN);
}

static void check_window(void) {
    visit();
    enter_tab(5);
    to_modify();
    CHECK(cursor() == 5 && grid_kind == CREATOR_KIND_MODIFY, "the cursor reaches Modify (%u)", cursor());
    worn_item = 0;
    CHECK(press(OK) && !slider_open() && count() == 6 && last_sound == 0x618, "no window for an avatar without a listed hairstyle");
    worn_item = 100;
    CHECK(press(OK) && slider_open() && number == 50 && bar == 0.5f, "A opens the window at 50 (%u)", number);
    CHECK(count() == 7 && cursor() == 1 && !text[0][0] && grid_kind == CREATOR_KIND_VALUE && last_sound == 0x614, "7 rows, the cursor on the second, the first empty");
    for (int i = 1; i < 7; i++) {
        char want[8];
        snprintf(want, sizeof want, "T%d", i);
        CHECK(!strcmp(text[i], want), "row %d reads %s", i, text[i]);
    }
    CHECK(!press(UP) && cursor() == 1 && !text[0][0], "Up stays off the first row (%u)", cursor());
    for (int i = 0; i < 20; i++) CHECK(press(RIGHT), "Right is ours");
    CHECK(number == 70 && fit_is(120, 0, 0, 0, 0) && last_sound == 0x62c, "20 steps right: 70, 120 %% (%u)", number);
    CHECK(press(0x8000000) && number == 69 && press(0x2000000) && number == 70, "the directions' other codes count too");
    CHECK(press(OK) && fit_is(120, 0, 0, 0, 0), "A on a value does nothing");
    CHECK(!press(DOWN) && cursor() == 2 && number == 50, "Down goes to the next value");
    press(LEFT);
    CHECK(fit_is(120, -2, 0, 0, 0) && number == 49, "a step is 2 mm");
    press(DOWN), press(RIGHT), press(DOWN), press(LEFT), press(DOWN), press(RIGHT);
    CHECK(fit_is(120, -2, 2, -2, 1), "each row has its own value");
    for (int i = 0; i < 120; i++) press(RIGHT);
    CHECK(fit_is(120, -2, 2, -2, 50) && number == 100 && bar == 1.0f, "the slider ends at 100");
    CHECK(!press(STICK) && slider_open(), "the camera leaves the window open");
    press(DOWN);
    CHECK(cursor() == 6 && number == 50 && press(RIGHT) && fit_is(120, -2, 2, -2, 50), "Reset has no value of its own");
    CHECK(press(OK) && fit_is(100, 0, 0, 0, 0) && slider_open(), "A on Reset: unchanged");
    int built = builds;
    CHECK(press(B) && !slider_open() && count() == 6 && cursor() == 5 && builds == built + 1 && !strcmp(text[0], "game") && last_sound == 0x61c, "B goes back to Modify");
    CHECK(grid_kind == CREATOR_KIND_MODIFY && cats[0x1c0 + 0x35] && !press(B), "a second B is the game's");
    press(OK);
    CHECK(!press(L) && !slider_open() && count() == 6, "L closes the window and goes to the game");
    press(OK);
    refuses = 1;
    CHECK(press(RIGHT) && number == 50 && last_sound == 0x618, "a value that cannot be kept is refused");
    refuses = 0;
    put16(ui + CREATOR_UI_TAB, 6);
    cpu.x[0] = A(ui);
    creator_modify_tick(&cpu);
    CHECK(!slider_open(), "another tab closes the slider");
    CHECK(!press(OK) && !press(RIGHT), "and gets its buttons");
    // two presses in one frame
    enter_tab(5);
    to_modify();
    press_all((uint32_t[]){OK, RIGHT, STICK, RIGHT}, 4);
    CHECK(lefts == 1 && left[0] == STICK && number == 52, "ours are taken out, the rest stay in order (%d, %u)", lefts, number);
    press(B);
}

static void check_eight(void) {
    visit();
    enter_tab(7);
    CHECK(count() == 7 && !strcmp(label, "lay06") && row8_drawn && row8_kind == CREATOR_KIND_MODIFY && !strcmp(text[7], "T0") && row8_alive == 1,
          "8 rows: the last is drawn into the 8th pane (%s)", label);
    for (int i = 0; i < 6; i++) CHECK(!press(DOWN), "the game moves the cursor");
    CHECK(cursor() == 6 && kind_at(6) == 12, "the cursor is on the game's last row");
    CHECK(press(DOWN) && cursor() == 6 && kind_at(6) == CREATOR_KIND_MODIFY && !strcmp(label, "lay07") && row8_kind == 6 && kind_at(0) == 7 &&
              grid_kind == CREATOR_KIND_MODIFY && last_sound == 0x610, "Down once more: rows 2 to 8");
    press(OK);
    CHECK(count() == 7 && slider_open() && !strcmp(label, "lay05") && !row8_drawn, "the window has 7 rows");
    press(B);
    CHECK(cursor() == 6 && creator_ui_kind(A(ui)) == CREATOR_KIND_MODIFY && !strcmp(label, "lay07"), "B: back on Modify");
    for (int i = 0; i < 6; i++) press(UP);
    CHECK(cursor() == 0 && kind_at(0) == 7, "up to the first of the 7 shown");
    build();   // a pick builds the list again
    CHECK(kind_at(0) == 7 && !strcmp(label, "lay07"), "a pick keeps the rows shown");
    CHECK(press(UP) && cursor() == 0 && kind_at(0) == 6 && !strcmp(label, "lay06") && grid_kind == 6, "Up once more: rows 1 to 7");
    for (int i = 0; i < 7; i++) press(DOWN);
    CHECK(creator_ui_kind(A(ui)) == CREATOR_KIND_MODIFY && !strcmp(label, "lay07"), "7 times Down: on Modify");
    enter_tab(7);
    CHECK(kind_at(0) == 6 && row8_alive == 1, "the tab opens on rows 1 to 7, the 8th row's data is made once");
    cpu.x[0] = A(cats);
    creator_modify_list_gone(&cpu);
    CHECK(!row8_alive, "it goes with the widget");
    creator_modify_list_gone(&cpu);
    CHECK(!row8_alive, "once");
    visit();
    has_pane8 = 0;
    enter_tab(7);
    CHECK(count() == 7 && kind_at(0) == 6 && kind_at(6) == 12 && !strcmp(label, "lay05") && !press(OK), "without the pane: the game's 7 rows");
    CHECK(!press(DOWN), "and its cursor");
    has_pane8 = 1;
}

// Every direction from every row of a tab with rows rows of the game's own and Modify: where the cursor is then.
static void check_directions(int rows) {
    static const uint32_t ev[2][4] = {{UP, DOWN, LEFT, RIGHT}, {0x1000000, 0x4000000, 0x8000000, 0x2000000}};
    static const char *const name[] = {"Up", "Down", "Left", "Right"};
    int n = rows + 1;
    uint32_t kinds[8];
    visit();
    enter_tab(rows);
    for (int i = 0; i < n; i++) {
        kinds[i] = creator_ui_kind(A(ui));
        CHECK((i == n - 1) == (kinds[i] == CREATOR_KIND_MODIFY), "%d rows: Modify is the last (%d is %#x)", n, i, kinds[i]);
        press(DOWN);
    }
    CHECK(creator_ui_kind(A(ui)) == kinds[0], "%d rows: Down goes round", n);
    for (int from = 0; from < n; from++)
        for (int way = 0; way < 4; way++)
            for (int code = 0; code < 2; code++)
                for (int below = 0; below < 2; below++) {   // the row reached from above or from below: with 8, either 7 may be shown
                    enter_tab(rows);
                    for (int i = 0; i < (below ? n - from : from); i++) press(below ? UP : DOWN);
                    CHECK(creator_ui_kind(A(ui)) == kinds[from], "%d rows: on row %d", n, from);
                    press(ev[code][way]);
                    int to = way == 0 ? (from + n - 1) % n : way == 1 ? (from + 1) % n : way == 2 ? 0 : n - 1;
                    CHECK(creator_ui_kind(A(ui)) == kinds[to] && grid_kind == kinds[to] && get32(cats + 0xc) == cursor(),
                          "%d rows: %s on row %d goes to kind %#x, not to row %d", n, name[way], from, creator_ui_kind(A(ui)), to);
                    CHECK(n < 8 || !strcmp(label, kind_at(0) == kinds[0] ? "lay06" : "lay07"), "the layout fits the rows shown (%s)", label);
                }
}

static void check_discard(void) {
    visit();
    creator_fit_put(0, 100, (CreatorFit){110, 4, 0, 0, 0});
    enter_tab(5);
    to_modify();
    press(OK), press(RIGHT), press(RIGHT), press(B);
    CHECK(fit_is(112, 4, 0, 0, 0), "changed");
    worn_item = 200;
    press(OK), press(LEFT), press(B);
    worn_item = 100;
    press(OK), press(DOWN), press(DOWN), press(DOWN), press(DOWN), press(DOWN), press(OK), press(B);
    CHECK(fit_is(100, 0, 0, 0, 0), "reset");
    creator_modify_discard();
    CHECK(fit_is(110, 4, 0, 0, 0), "discard: the value from before the visit");
    worn_item = 200;
    CHECK(fit_is(100, 0, 0, 0, 0), "and none for the other hairstyle");
    press(OK), press(RIGHT), press(B);
    creator_modify_new();
    creator_modify_discard();
    CHECK(fit_is(101, 0, 0, 0, 0), "a new visit keeps what the last one changed");
}

// Pages at the address the game's data has, for the pointers the code reads there.
static void map_at(uint64_t offset) {
    uint64_t at = (MAIN_BASE + offset) & ~0xffffull;
#ifdef _WIN32
    void *p = VirtualAlloc((void *)(uintptr_t)at, 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
    void *p = mmap((void *)(uintptr_t)at, 0x10000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
#endif
    if (p == (void *)(uintptr_t)at) return;
    printf("fatal cannot map the game's data at main+%#llx\n", (unsigned long long)offset);
    exit(2);
}

int main(void) {
    static uint8_t ready = 1;
    map_at(0x1d57590);
    ST64(MAIN_BASE + 0x1d57590, A(&ready));
    ST64(MAIN_BASE + 0x1d57598, 0x5005);
    map_at(0x1c75850);
    ST64(MAIN_BASE + 0x1c75850, MAIN_BASE + 0x333);
    ST64(MAIN_BASE + 0x1c75880, MAIN_BASE + 0x333);
    for (uint32_t s = 0x600; s < 0x630; s += 4) put32(ui + s, s);   // each sound word holds its own offset
    put64(ui + CREATOR_UI_CATS, A(cats)), put64(ui + 0x2050, A(slider));
    slider_vt[2] = slider_vt[3] = MAIN_BASE + 0x111, row_vt[0] = MAIN_BASE + 0x222;
    put64(slider, A(slider_vt)), put64(slider + 8, 1);
    check_row();
    hooks_built = 1;
    check_window();
    check_eight();
    for (int rows = 5; rows <= 7; rows++) check_directions(rows);
    check_discard();
    if (!failures) printf("ok\n");
    return failures != 0;
}
