// runtime/party_row10.c against a made-up menu: which of the game's functions run on our row, and what the menu's view keeps. The game's code is
// a list of the calls made (rt_call below).
#include "../runtime/party_row10.c"
#include <stdio.h>

static int fails, wanted = 1, made, pane = 1, ncalls;
static struct { uint64_t f, a, b; } calls[16];
#define WANT(ok) do { if (!(ok)) fails++, printf("line %d: %s\n", __LINE__, #ok); } while (0)
int mod_screen_rows(int list) { return list == MOD_LIST_PARTY ? wanted : 0; }
int party_layout_made(void) { return made; }
void rt_log(const char *f, ...) { (void)f; }
void *mem_kernel_alloc(uint64_t n, uint64_t align) { static _Alignas(16) uint8_t room[0x1000]; (void)align; return n <= sizeof room ? room : NULL; }

static uint64_t object[4];   // what the layout's handle points at: a count at +0x18
uint64_t rt_call(Cpu *c, uint64_t f, int n, ...) {
    va_list v;
    va_start(v, n);
    const uint64_t a = n > 0 ? va_arg(v, uint64_t) : 0, b = n > 1 ? va_arg(v, uint64_t) : 0;
    va_end(v);
    if (ncalls < 16) calls[ncalls].f = f, calls[ncalls].a = a, calls[ncalls++].b = b;
    if (f == F_FIND_PANE) {
        WANT(!strcmp((const char *)(uintptr_t)b, "mc_SubMenuTitle10"));
        ST64(c->x[8], pane ? (uint64_t)(uintptr_t)object : 0), ST32(c->x[8] + 8, pane ? 10 : 0xffffffffu);
        ((uint32_t *)object)[6] = 2;
    }
    for (int i = 0; i < 19; i++) c->x[i] = 0xdead;   // as the game's code leaves them
    c->x[30] = 0xdead;
    return 0;
}
static int called(uint64_t f) { int k = 0; for (int i = 0; i < ncalls; i++) k += calls[i].f == f; return k; }

static uint8_t menu[0x1600];
static uint64_t view;
static Cpu cpu;
static int ask(int what, uint64_t x0, uint64_t x1, uint64_t x2) {
    memset(&cpu, 0, sizeof cpu), ncalls = 0;
    cpu.x[0] = x0, cpu.x[1] = x1, cpu.x[2] = x2, cpu.x[3] = 1, cpu.x[18] = 18, cpu.x[30] = 30;
    const int r = rt_party_row10(&cpu, what);
    WANT(cpu.x[18] == 18 && cpu.x[30] == 30);
    return r;
}
static void as_it_was(int what, uint64_t x1, uint64_t x2) { WANT(!ask(what, view, x1, x2) && !ncalls && cpu.x[0] == view && cpu.x[1] == x1 && cpu.x[2] == x2); }
static uint32_t selected(void) { return LD32(view + V_SELECTED); }

int main(void) {
    view = (uint64_t)(uintptr_t)menu + MENU_VIEW;
    ST64(view + V_SUB_LIST, 1), ST32(view + V_SELECTED, 0xffffffffu), ST32(view + V_LIST, 1);
    // no mod wants the row, or the layout has no pane for it: the menu is the game's
    wanted = 0, ask(ROW10_BIND, view + V_FOOTER, 0, 0);
    WANT(!ncalls && !party_row10_ready(view));
    wanted = 1, pane = 0, ask(ROW10_BIND, view + V_FOOTER, 0, 0);
    WANT(called(F_FIND_PANE) == 1 && !called(F_ROW_BIND) && !party_row10_ready(view) && !party_row10_ready(0));
    for (int what = ROW10_UNBIND; what <= ROW10_SELECT; what++) as_it_was(what, 1, 9);
    pane = 1, ask(ROW10_BIND, view + V_FOOTER, 0, 0);
    WANT(called(F_ROW_BIND) == 1 && party_row10_ready(view) && ((uint32_t *)object)[6] == 1);   // the handle is given back
    // another menu's view, and the menu's own rows, stay with the game
    WANT(!ask(ROW10_ROW, 0x1000, 1, 9) && cpu.x[0] == 0x1000 && !party_row10_ready(0x1000));
    as_it_was(ROW10_ROW, 1, 8), as_it_was(ROW10_ROW, 0, 9);
    WANT(!ask(ROW10_ROW, view, 1, 9) && cpu.x[0] == ours && !cpu.x[2] && cpu.x[1] == 1 && cpu.x[3] == 1);
    WANT(!ask(ROW10_STEP, view, 0, 0) && called(F_ROW_STEP) == 1 && cpu.x[0] == view);
    WANT(!ask(ROW10_COUNT, view, 1, 9) && called(F_SHOW_ROW) == 1);
    as_it_was(ROW10_COUNT, 1, 10), as_it_was(ROW10_COUNT, 0, 8);
    // the cursor: onto the tenth, over it again, back to another, and none
    ST32(view + V_SELECTED, 8);
    as_it_was(ROW10_SELECT, 7, 0), as_it_was(ROW10_SELECTED, 0, 0), as_it_was(ROW10_DESELECT, 0, 0);
    WANT(ask(ROW10_SELECT, view, 9, 0) && calls[0].f == F_DESELECT && calls[0].a == view && calls[1].f == F_SELECT && calls[1].a == ours && !calls[1].b && selected() == 9);
    as_it_was(ROW10_SELECT, 9, 0);
    WANT(!ask(ROW10_SELECTED, view, 0, 0) && cpu.x[0] == ours);
    WANT(!ask(ROW10_SELECT, view, 0, 0) && called(F_DESELECT) == 1 && calls[0].a == ours && selected() == 0xffffffffu && cpu.x[0] == view);   // the game selects row 0
    ST32(view + V_SELECTED, 9);
    WANT(ask(ROW10_DESELECT, view, 0, 0) && calls[0].a == ours && selected() == 0xffffffffu);
    ST32(view + V_LIST, 0), ST32(view + V_SELECTED, 9);   // the main rows are up
    as_it_was(ROW10_SELECTED, 0, 0), as_it_was(ROW10_SELECT, 9, 0), as_it_was(ROW10_DESELECT, 0, 0);
    // the tenth child has no red dot, wherever it is shown
    const uint64_t m = (uint64_t)(uintptr_t)menu;
    WANT(ask(ROW10_DOT, m, 1, 9) && !cpu.x[0]);
    WANT(!ask(ROW10_DOT, m, 1, 8) && cpu.x[0] == m && !ask(ROW10_DOT, m, 0, 9) && cpu.x[0] == m);
    for (uint32_t i = 0; i < 10; i++) ST32(m + MENU_SHOWN + 4 * i, i < 7 ? i : i + 1);
    WANT(!ask(ROW10_SET_DOT, view, 1, 8) && !cpu.x[3]);
    WANT(!ask(ROW10_SET_DOT, view, 1, 7) && cpu.x[3] == 1 && !ask(ROW10_SET_DOT, view, 0, 8) && cpu.x[3] == 1);
    WANT(!ask(ROW10_SET_DOT, view, 1, 0xffffffffu) && cpu.x[3] == 1);
    // the menu closes; the next one binds again, and with the mod turned off since the start only to hide the pane the layout has
    WANT(!ask(ROW10_UNBIND, view, 0, 0) && called(F_DOT_LEAVE) == 1 && !party_row10_ready(view));
    as_it_was(ROW10_ROW, 1, 9);
    made = 1, wanted = 0, ask(ROW10_BIND, view + V_FOOTER, 0, 0);
    WANT(party_row10_ready(view) && called(F_SHOW_ROW) == 1 && calls[ncalls - 1].f == F_SHOW_ROW && calls[ncalls - 1].a == ours + ROW && !calls[ncalls - 1].b);
    printf("%d failures\n", fails);
    return fails != 0;
}
