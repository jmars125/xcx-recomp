// Art Book: a page in the game's menu with every art your party has learned, sorted and filtered as you like. An example of a page
// (docs/mod-screens.md): a list that scrolls, a popup, facts, names and pictures of the game, and texts in two languages.
//
//   clang --target=wasm32 -O2 -nostdlib -ffreestanding -I tools/wasm_mod -Wl,--no-entry,-z,stack-size=8192,--max-memory=131072 main.c -o main.wasm
#include "mod_api.h"

enum { ROWS = 11, ARTS = 170, KINDS = 7, SORTS = 3, WHITE = 0xf0f4faff, SOFT = 0xa8b4c4ff, CYAN = 0x90e0f0ff, GOLD = 0xf0c85aff };
enum { BY_GAME, BY_POWER, BY_COOLDOWN };
static const char *const kind_name[KINDS] = {"{kind-all}", "{kind-melee}", "{kind-ranged}", "{kind-debuff}", "" /* no art has 4 */, "{kind-buff}", "{kind-aura}"};
static const char *const sort_name[SORTS] = {"{sort-game}", "{sort-power}", "{sort-cooldown}"};

static uint32_t member, kind, sort, at, top, popup;   // what the player has chosen
static uint32_t pc, arts[ARTS], n, all, stale;        // the list that makes, and how many members there are

// ---- one text at a time, put together from words and numbers
static char buffer[256];
static uint32_t len;
static void word(const char *s) { while (*s && len < sizeof buffer - 1) buffer[len++] = *s++; }
static void number(uint32_t v) {
    char digits[10];
    int k = 0;
    do digits[k++] = (char)('0' + v % 10); while (v /= 10);
    while (k && len < sizeof buffer - 1) buffer[len++] = digits[--k];
}
static const char *made(void) { return buffer[len] = 0, len = 0, buffer; }
static const char *of(const char *before, uint32_t row, const char *after) { return word(before), number(row), word(after), made(); }   // of("{art.", 12, "}")
static const char *seconds(uint32_t ticks) {   // of 1/30 s, with one decimal; the text has the point or the comma
    word("{seconds|"), number(ticks / 30), word("|"), number(ticks % 30 / 3), word("}");
    return made();
}

// ---- the list
static uint32_t level_of(uint32_t who, uint32_t art) { return fact(PC_ART_LEVEL, who, art); }
static uint32_t worth(uint32_t art) { return sort == BY_POWER ? fact(ART_POWER, art, level_of(pc, art)) : fact(ART_RECHARGE, art, level_of(pc, art)); }

// The strongest first, or the quickest; alike ones keep the game's order. By merging, as a frame has only so many steps.
static void sort_list(void) {
    static uint32_t value[ARTS], art_to[ARTS], value_to[ARTS];
    for (uint32_t i = 0; i < n; i++) value[i] = worth(arts[i]);
    for (uint32_t part = 1; part < n; part *= 2) {
        for (uint32_t from = 0; from < n; from += 2 * part) {
            const uint32_t half = from + part < n ? from + part : n, end = half + part < n ? half + part : n;
            for (uint32_t a = from, b = half, to = from; to < end; to++) {
                const int second = a == half || (b < end && (sort == BY_POWER ? value[b] > value[a] : value[b] < value[a]));
                const uint32_t k = second ? b++ : a++;
                art_to[to] = arts[k], value_to[to] = value[k];
            }
        }
        for (uint32_t i = 0; i < n; i++) arts[i] = art_to[i], value[i] = value_to[i];
    }
}

// Read once before a frame that needs it, however many buttons came before: a fact costs 96 steps, and a frame has 100,000.
// ARTS is a few more than the game has, and few enough for that.
static void read_list(void) {
    stale = 0, all = 0, n = 0;
    while (fact(ROSTER, all, 0) != (uint32_t)NOBODY) all++;
    if (all) member %= all;
    pc = fact(ROSTER, member, 0);
    for (uint32_t i = 0, art; pc != (uint32_t)NOBODY && n < ARTS && (art = fact(PC_ART, pc, i)); i++)
        if (!kind || fact(ART_KIND, art, 0) == kind) arts[n++] = art;
    if (sort != BY_GAME) sort_list();
    at = top = 0;
}

void MOD_EXPORT(screen_open)(void) { stale = 1; }

void MOD_EXPORT(screen_input)(uint32_t down, uint32_t held) {
    (void)held;
    if (popup) {
        if (down & (PAD_A | PAD_B)) popup = 0;
        return;
    }
    if (down & PAD_B) screen_close();
    if (down & (PAD_L | PAD_R) && all) member = (member + (down & PAD_R ? 1 : all - 1)) % all, stale = 1;
    if (down & PAD_X) kind = kind == 3 ? 5 : (kind + 1) % KINDS, stale = 1;
    if (down & PAD_Y) sort = (sort + 1) % SORTS, stale = 1;
    if (stale) return;   // the list on the screen is no longer the one meant
    if (down & PAD_A && n) popup = 1;
    if (down & PAD_DOWN && n) at = (at + 1) % n;
    if (down & PAD_UP && n) at = (at + n - 1) % n;
    if (at < top) top = at;
    if (at >= top + ROWS) top = at - ROWS + 1;
}

// ---- the page
static void draw_member(void) {
    piece(PIECE_BUTTON, "{button.l}", 40, 52, 30, 48);
    rect(76, 48, 520, 56, 0x2c323eeb, 0x788ca580, 1);
    picture(of("pc.", pc, ""), 80, 50, 54, 52, 0xffffffff);
    text_fit(of("{pc.", pc, "}"), 148, 54, 21, 280, WHITE, 0);
    const uint32_t cls = fact(PC_CLASS, pc, 0);
    word("{class-rank|{class."), number(cls), word("}|"), number(fact(PC_RANK, pc, 0)), word("}");
    text_fit(made(), 148, 80, 15, 280, SOFT, 0);
    picture(of("class.", cls, ""), 446, 54, 44, 44, 0xffffffff);
    text(of("{level|", fact(PC_LEVEL, pc, 0), "}"), 584, 64, 21, 0, WHITE, RIGHT);
    piece(PIECE_BUTTON, "{button.r}", 602, 52, 30, 48);
}

static void draw_list(void) {
    piece(PIECE_WINDOW, "{arts}", 40, 118, 592, 536);
    word("{shown|"), word(kind_name[kind]), word("|"), word(sort_name[sort]), word("}");
    text(made(), 618, 124, 14, 0, CYAN, RIGHT);
    if (!n) text("{none}", 336, 360, 18, 0, SOFT, CENTER);
    for (uint32_t i = top; i < n && i < top + ROWS; i++) {
        const float y = 154 + 45 * (float)(i - top);
        const uint32_t art = arts[i], level = level_of(pc, art);
        if (i == at) piece(PIECE_CURSOR, "", 48, y, 572, 43);
        picture(of("art.", art, ""), 56, y + 2, 39, 39, 0xffffffff);
        text_fit(of("{art.", art, "}"), 108, y + 11, 18, 330, WHITE, 0);
        if (sort == BY_POWER) text(of("{percent|", worth(art), "}"), 530, y + 12, 16, 0, GOLD, RIGHT);
        if (sort == BY_COOLDOWN) text(seconds(worth(art)), 530, y + 12, 16, 0, GOLD, RIGHT);
        text(of("{level|", level, "}"), 606, y + 12, 16, 0, SOFT, RIGHT);
    }
    if (n > ROWS) {
        rect(624, 154, 3, 495, 0xffffff20, 0, 0);
        rect(624, 154 + 495 * (float)top / (float)n, 3, 495 * (float)ROWS / (float)n, CYAN, 0, 0);
    }
}

static void draw_art(uint32_t art) {
    piece(PIECE_WINDOW, "{about}", 652, 48, 588, 606);
    picture(of("art.", art, ""), 672, 88, 92, 92, 0xffffffff);
    text_fit(of("{art.", art, "}"), 784, 94, 25, 440, WHITE, 0);
    const uint32_t k = fact(ART_KIND, art, 0), cost = fact(ART_TP_COST, art, 0);
    float x = 784;
    if (k && k < KINDS) x += text_fit(kind_name[k], x, 130, 16, 200, CYAN, 0) + 20;
    if (cost) text_fit(of("{tp-cost|", cost, "}"), x, 130, 16, 200, GOLD, 0);
    text_fit(of("{art.", art, ".range}"), 784, 156, 15, 440, SOFT, 0);
    line(672, 200, 1220, 200, 0x96c8eb50, 1);
    const float high = para(of("{art.", art, ".about}"), 672, 214, 17, 548, 24, 0xdce4eeff);
    const float y = 214 + (high > 120 ? high : 120) + 16;
    const uint32_t mine = level_of(pc, art);
    uint32_t most = 1;
    for (uint32_t l = 1; l <= 5; l++) if (fact(ART_POWER, art, l) > most) most = fact(ART_POWER, art, l);
    text("{power}", 760, y, 14, 0, SOFT, 0);
    text("{cooldown}", 1220, y, 14, 0, SOFT, RIGHT);
    for (uint32_t l = 1; l <= 5; l++) {
        const float row = y + 24 + 34 * (float)(l - 1);
        const uint32_t power = fact(ART_POWER, art, l), color = l == mine ? WHITE : 0x8894a4ff;
        if (l == mine) rect(664, row - 4, 564, 30, 0x14505880, 0x5ae6f0a0, 1);
        text(of("{level|", l, "}"), 676, row + 2, 16, 0, color, 0);
        if (power) bar(760, row + 6, 240, 10, (float)power / (float)most, l == mine ? CYAN : 0x5a7890ff), text(of("{percent|", power, "}"), 1080, row + 2, 16, 0, color, RIGHT);
        text(seconds(fact(ART_RECHARGE, art, l)), 1220, row + 2, 16, 0, color, RIGHT);
    }
}

static void draw_popup(uint32_t art) {   // who else knows it
    uint32_t who, count = 0;
    for (uint32_t i = 0; (who = fact(ROSTER, i, 0)) != (uint32_t)NOBODY; i++) count += level_of(who, art) > 0;
    const uint32_t left = (count + 1) / 2;
    const float h = 70 + 50 * (float)left, y = 360 - h / 2;
    rect(0, 0, 1280, 720, 0x00000090, 0, 0);
    piece(PIECE_POPUP, of("{who|{art.", art, "}}"), 340, y, 600, h);
    count = 0;
    for (uint32_t i = 0; (who = fact(ROSTER, i, 0)) != (uint32_t)NOBODY; i++) {
        const uint32_t level = level_of(who, art);
        if (!level) continue;
        const float px = 364 + 286 * (float)(count / left), py = y + 34 + 50 * (float)(count % left);
        uint32_t set = 0;
        for (uint32_t s = 0; s < 8; s++) set |= fact(PC_PALETTE, who, s) == art;
        picture(of("pc.", who, ""), px, py, 44, 42, 0xffffffff);
        text_fit(of("{pc.", who, "}"), px + 54, py + 10, 17, 120, WHITE, 0);
        text(of("{level|", level, "}"), px + 234, py + 11, 15, 0, SOFT, RIGHT);
        if (set) piece(PIECE_TICK, "", px + 242, py + 10, 20, 20);   // on that member's palette
        count++;
    }
}

void MOD_EXPORT(screen_draw)(uint32_t ms) {
    (void)ms;
    if (stale) read_list();
    crumb("{crumb}");
    if (pc == (uint32_t)NOBODY) {
        text("{none}", 640, 340, 20, 0, SOFT, CENTER);
    } else {
        draw_member();
        draw_list();
        if (n) draw_art(arts[at]);
        if (popup) draw_popup(arts[at]);
    }
    hint(BUTTON_B, "{back}");
    if (popup) return;
    hint(BUTTON_Y, "{sort}"), hint(BUTTON_X, "{filter}"), hint(BUTTON_A, "{who-knows}");
    hint(BUTTON_L, "{member}");
}
