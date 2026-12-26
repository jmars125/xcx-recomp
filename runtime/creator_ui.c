// The character creator's UI object, for the creator hooks (creator_ui.h; docs/character-creator.md).
//
// The creator keeps one UI object while it is open (New Game and the field's avatar editing use the same class). Its
// update runs every frame and is the creator object's own member (main+0x76a7b4 stores it at UI+0x668), so its x0 is
// the UI. The hooks that read the UI ask creator_ui() first: the grid widget's set-cursor is shared code, and the object
// is freed when the creator closes, so outside the creator they read nothing. The first creator_ui() that finds the
// creator gone drops the object, so nothing keeps the freed address and the next creator is noted (and logged) as new.
#include "creator_ui.h"
#include "avatar_beard.h"
#include "host.h"
#include "platform/platform.h"

static uint64_t ui_obj;
static uint64_t seen_at;   // frame_step_ticks() when ui_obj was last seen

void creator_ui_seen(uint64_t ui) {
    if (!ui) return;
    __atomic_store_n(&seen_at, frame_step_ticks(), __ATOMIC_RELAXED);
    if (__atomic_exchange_n(&ui_obj, ui, __ATOMIC_RELAXED) != ui) rt_log("creator: UI object %#llx", (unsigned long long)ui);
}

void creator_ui_tick(Cpu *c) {
    creator_ui_seen(c->x[0]);
    avatar_beard_tick(c->x[0]);
}

// The question's state word, read only while its page is committed: the object is freed when the creator closes. The
// page check is a system call on Windows, so the answer is kept for the tick it was worked out in.
static int question_up(uint64_t ui, uint64_t now) {
    static uint64_t asked_at = ~0ull, asked_ui;
    static int answer;
    if (__atomic_load_n(&asked_at, __ATOMIC_ACQUIRE) == now && __atomic_load_n(&asked_ui, __ATOMIC_RELAXED) == ui)
        return __atomic_load_n(&answer, __ATOMIC_RELAXED);
    uint64_t a = ui + CREATOR_UI_STATE, page = a & ~0xfffull, end;
    int st = plat_mem_state(page, page + 0x1000, &end);
    uint32_t state = st == PLAT_PROT_RW || st == PLAT_PROT_READ ? LD32(a) : 0;
    int up = state == CREATOR_UI_QUESTION || state == CREATOR_UI_QUESTION_EDIT;
    __atomic_store_n(&answer, up, __ATOMIC_RELAXED);
    __atomic_store_n(&asked_ui, ui, __ATOMIC_RELAXED);
    __atomic_store_n(&asked_at, now, __ATOMIC_RELEASE);
    return up;
}

uint64_t creator_ui(void) {
    uint64_t ui = __atomic_load_n(&ui_obj, __ATOMIC_RELAXED);
    if (!ui) return 0;
    uint64_t now = frame_step_ticks(), age = now - __atomic_load_n(&seen_at, __ATOMIC_RELAXED);
    if (age < CREATOR_UI_LIVE_TICKS) return ui;
    if (age < CREATOR_UI_QUESTION_TICKS && question_up(ui, now)) return ui;
    // gone: drop it unless a creator_ui_seen() has just noted another object
    if (__atomic_compare_exchange_n(&ui_obj, &ui, 0, 0, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
        rt_log("creator: UI object %#llx gone", (unsigned long long)ui);
    return 0;
}

uint64_t creator_ui_ctl(uint64_t ui) {
    uint64_t holder = LD64(ui + CREATOR_UI_CHAR);
    uint64_t w = holder ? LD64(holder + 0x28) : 0;
    return w ? LD64(w + 0x7e8) : 0;
}
