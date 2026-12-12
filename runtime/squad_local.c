// Squad tasks with no server: start a squad task (a BLADE mission, SCL_SquadMissionList row) locally while the player
// is in a simulated online squad (sim_online.c), from every controller read: sim_online.c sim_online_on_input calls
// squad_local_poll from the game's own GetNpadStates call (ov_input.c npad_states), so it runs on the game thread that
// reads the pad, never on a thread of ours.
//
// The game's squad task manager (an object M at *(*(main+0x1d55e30)), updated every frame by main+0x17c898 from the
// game loop) is normally fed by the online layer: a task document arrives from the server and main+0x17e26c(M, doc)
// applies it. That function fills M from the mission row (main+0x17c090: the five targets, from table index 183),
// works out each target's remaining count (the document's count minus the player's own not yet acknowledged ones,
// kept in the squad session object at M+0xe8, from +0x1bc), stores the start and end times, and when the document's
// state code is 2 starts the task (main+0x17e750: M+0x18 = 2). Offline, M+0xe8 is empty and nothing ever arrives.
//
// Tasks run while the player is in a simulated squad (Connect to Server, then a squad choice, or the test key
// XCX_SIM_JOINED=1; sim_online_joined). Joining turns on the squad_local patch set; leaving the squad ends the
// running task (state code 3) while the world is still loaded, and then turns the patch set off. The start: ten
// seconds after joining (once the world is loaded) it picks a mission row, builds that document and an empty session
// object here (state 2, so the frame update keeps them), puts the session at M+0xe8 and calls main+0x17e26c. The
// session stays ours after a task ends (M+0xe8 keeps pointing at it until the next start fills it again). The row's
// five targets and their counts and its time limit come from the game's own tables through the game's own readers (main+0x34bbb0 table by index, main+0x3ddbcc a cell by
// column name and row): SCL_SquadMissionList (183) TargetType<n> / SquadTarget<n> / LimitTime / OrderCondition, the
// count in SCL_SquadTargetEnemy (184) or SCL_SquadTargetItem (185). The pick: random among the rows whose
// OrderCondition is 0 (assumption: the others, condition 5809, are gated on progress the hook does not check yet),
// among the 25 rows the 2.0.0 table has (N_MISSIONS; rows a mod adds past those are not picked).
// Schedule: back to back, each task for its row's time limit (LimitTime, an hour for the rows seen so far); a task
// completed early leaves the rest of its time free, a task that runs out is followed at once. XCX_SQUAD_TASK=<row>[:<c1>,...,<c5>] forces the row (and the counts), XCX_SQUAD_MINUTES the
// time limit. Logs M's state, times and slot counts about once a minute and at each change ("squad local:").
//
// The clock: the Navigation Panel's Squad Tasks tab gets its time left from main+0x17d810, which takes "now" from the
// online session (main+0x3bd044, the server's time) and uses 0 when there is none. So after the start, every
// controller read stores M's start and end relative to now (start - now, end - now, in ms): with "now" 0 the panel
// shows the real time left. At the end time the document is applied again with state code 3 (ended).
//
// Counting: with the squad_local patch set the game's own kill and pickup handlers count down M's slots and add each
// kill to the session's own count (+0x1bc + 8 * slot), the kills the server has not acknowledged yet. Online, the
// server's next document carries the squad's remaining counts and main+0x17e26c marks a task cleared when its count
// there is 0. Here the hook plays the server: when the own counts change it takes them off the document's counts,
// zeroes them (acknowledged) and applies the document again. All five cleared ends the task (state code 3).
//
// Test knob XCX_SQUAD_FAKE_KILLS=<slot>:<n>[,<slot>:<n>...]: from 20 s after the start, one call a second of the
// game's slot counter main+0x17c550(M, slot 1-5, tickets 3), the call a real kill or pickup of that slot's target makes,
// n times per slot in order. It tests the counting, clearing and reward path without a fight.
// Document layout (from main+0x17e26c): +0x10 u16 mission row, +0x18 u64 instance, +0x28 u32 state code (1 ready,
// 2 started, 3 ended), +0x30/+0x38/+0x40/+0x48/+0x50 u32 the five remaining counts, +0x60/+0x68 i64 start/end (ms).
// M: +0x18 state, slots at +0x34 + 0x16*i (+0 on, +2 cleared, +0x10 remaining), +0xa4 length (s), +0xac cleared
// bits, +0xcc cleared count, +0xd0/+0xd8 start/end (ms).
#include "host.h"
#include "test_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define M_PTR_SLOT 0x1d55e30ull   // main+: address of the pointer to M
#define APPLY_FN 0x17e26cull      // main+: apply a task document to M
#define COUNT_FN 0x17c550ull      // main+: count one for a slot (M, slot, tickets)
#define TICKET_FN 0x15d7ecull     // main+: add Material Tickets (object, amount, 1), as COUNT_FN does per count
#define TICKET_OBJ 0x1d55a20ull   // main+: address of the pointer to the pointer to TICKET_FN's object
#define T_MISSION 183u
#define T_ENEMY 184u
#define T_ITEM 185u
#define N_MISSIONS 25u

static _Alignas(16) uint8_t sess[0x400];
static _Alignas(16) uint8_t doc[0x100];
static int keys_read, wanted, done;
static unsigned row, counts[5], minutes = 60, forced_row, forced_counts, forced_minutes;
static int kinds[5];              // each slot's target: 0 enemies, 1 collectibles (squad mates' focus, sim_roster.c)
static unsigned tough[5];         // each slot's TRTicket amount: how tough the target is (squad mates' picks)
static unsigned bonus_one, bonus_all;   // MCRTicketS / MCRTicketG: tickets for a target cleared / all five
static unsigned paid;             // bonuses paid for this task: bit i a target, bit 5 all five
static uint64_t contrib_at;       // when squad mates last chipped in (ms)
static uint64_t next_at, instance;
static uint64_t loaded_at, log_at;   // when the world was first seen loaded in this squad, the last "now" log (ms)

static uint64_t t_start, t_end;
static int ended;
static int fk_slot[8], fk_n[8], fk_count, fk_i, fk_done_n;
static uint64_t fk_next;

static uint32_t own_sum(uint64_t M) {
    uint64_t e8;
    memcpy(&e8, (const uint8_t *)(uintptr_t)M + 0xe8, 8);
    if (!e8) return 0;
    uint32_t sum = 0, v;
    for (int i = 0; i < 5; i++) memcpy(&v, (const uint8_t *)(uintptr_t)e8 + 0x1bc + 8 * i, 4), sum += v;
    return sum;
}

static void apply(Cpu *c, uint64_t M, uint32_t code, const char *why) {
    memcpy(doc + 0x28, &code, 4);
    const RtLoaded *m = ldr_module(0);
    Cpu saved = *c;
    rt_log("squad local: applying the document (state %u): %s", code, why);
    rt_call(c, m->base + APPLY_FN, 2, M, (uint64_t)(uintptr_t)doc);
    *c = saved;
}

// Material Tickets to the player through the game's own call (COUNT_FN pays its per-count tickets the same way).
static void tickets(Cpu *c, unsigned n, const char *why) {
    const RtLoaded *m = ldr_module(0);
    uint64_t p = m ? *(const uint64_t *)(uintptr_t)(m->base + TICKET_OBJ) : 0;
    uint64_t obj = p ? *(const uint64_t *)(uintptr_t)p : 0;
    if (!n || !obj) {
        rt_log("squad local: bonus (%s) not paid: %s", why, !n ? "no amount in the mission row" : "no ticket object");
        return;
    }
    Cpu saved = *c;
    rt_call(c, m->base + TICKET_FN, 3, obj, (uint64_t)n, (uint64_t)1);
    *c = saved;
    rt_log("squad local: bonus: %u Material Tickets (%s)", n, why);
}

static uint64_t now_ms(void) {
    struct timespec ts;
    timespec_get(&ts, TIME_UTC);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static unsigned cell(Cpu *c, unsigned table, const char *col, unsigned id) { return sim_table_cell(c, table, col, id); }

// Fill row, counts and minutes for a mission row from the tables (what is not forced); 0 when no row can start.
static int read_row(Cpu *c) {
    if (!forced_row) {
        unsigned ok[N_MISSIONS], n = 0;
        for (unsigned r = 1; r <= N_MISSIONS; r++)
            if (cell(c, T_MISSION, "OrderCondition", r) == 0 && cell(c, T_MISSION, "LimitTime", r)) ok[n++] = r;
        uint64_t x = now_ms() ^ (instance * 0x9E3779B97F4A7C15ull);   // splitmix64: the wall clock is the only seed
        x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull, x = (x ^ (x >> 27)) * 0x94D049BB133111EBull, x ^= x >> 31;
        if (!n) return 0;   // no row to start (the tables unreadable)
        unsigned pick = (unsigned)(x % n);
        if (n > 1 && ok[pick] == row) pick = (pick + 1) % n;   // not the same mission twice in a row
        row = ok[pick];
    }
    for (int i = 0; i < 5; i++) {
        char a[24], b2[24];
        snprintf(a, sizeof a, "TargetType%d", i + 1), snprintf(b2, sizeof b2, "SquadTarget%d", i + 1);
        unsigned type = cell(c, T_MISSION, a, row), tgt = cell(c, T_MISSION, b2, row);
        kinds[i] = type != 0;
        snprintf(a, sizeof a, "TRTicket%d", i + 1);
        tough[i] = cell(c, T_MISSION, a, row);
        if (!forced_counts) counts[i] = tgt ? cell(c, type ? T_ITEM : T_ENEMY, "Count", tgt) : 0;
    }
    // the completion bonuses online paid every squad member (a player guide's ranges match these two columns)
    bonus_one = cell(c, T_MISSION, "MCRTicketS", row), bonus_all = cell(c, T_MISSION, "MCRTicketG", row);
    rt_log("squad local: bonuses: %u a target, %u all five", bonus_one, bonus_all);
    if (!forced_minutes) {
        minutes = cell(c, T_MISSION, "LimitTime", row);
        if (!minutes) minutes = 60;
    }
    rt_log("squad local: mission row %u: counts %u %u %u %u %u, %u minutes", row, counts[0], counts[1], counts[2],
           counts[3], counts[4], minutes);
    return 1;
}

static int squad_set = -2;

// 1 when this build has the squad_local patch set (the 2.0.0 update).
static int squad_available(void) {
    if (squad_set == -2) squad_set = rt_patch_set("squad_local");
    return squad_set >= 0;
}

static uint64_t find_m(void) {
    const RtLoaded *m = ldr_module(0);
    if (!m) return 0;
    uint64_t p = *(const uint64_t *)(uintptr_t)(m->base + M_PTR_SLOT);
    return p ? *(const uint64_t *)(uintptr_t)p : 0;
}

static void log_m(const char *what, uint64_t M) {
    const uint8_t *b = (const uint8_t *)(uintptr_t)M;
    uint32_t st, len, bits, ncl;
    uint64_t t0, t1, e8;
    memcpy(&st, b + 0x18, 4), memcpy(&len, b + 0xa4, 4), memcpy(&bits, b + 0xac, 4), memcpy(&ncl, b + 0xcc, 4);
    memcpy(&t0, b + 0xd0, 8), memcpy(&t1, b + 0xd8, 8), memcpy(&e8, b + 0xe8, 8);
    uint32_t own[5] = {0};
    if (e8) for (int i = 0; i < 5; i++) memcpy(&own[i], (const uint8_t *)(uintptr_t)e8 + 0x1bc + 8 * i, 4);
    char sl[160];
    size_t n = 0;
    for (int i = 0; i < 5; i++) {
        const uint8_t *s = b + 0x34 + 0x16 * i;
        uint16_t rem;
        memcpy(&rem, s + 0x10, 2);
        n += (size_t)snprintf(sl + n, sizeof sl - n, " %d:%s%u%s", i + 1, s[0] ? "" : "off/", rem, s[2] ? "/clear" : "");
    }
    long long left = t_end ? ((long long)t_end - (long long)now_ms()) / 1000 : 0;
    rt_log("squad local: %s: M %#llx state %u len %u s cleared %#x (%u) start %lld end %lld (%lld s left) session %#llx "
           "own %u %u %u %u %u;%s",
           what, (unsigned long long)M, st, len, bits, ncl, (long long)t0, (long long)t1, left, (unsigned long long)e8,
           own[0], own[1], own[2], own[3], own[4], sl);
}

// Every controller read, from sim_online.c sim_online_on_input after the rest of simulated online's poll.
void squad_local_poll(Cpu *c) {
    if (!keys_read && TEST_HOOKS_ON()) {   // the test keys, read once
        keys_read = 1;
        const char *e = test_key("XCX_SQUAD_TASK");
        if (e && *e) {
            int k = sscanf(e, "%u:%u,%u,%u,%u,%u", &row, &counts[0], &counts[1], &counts[2], &counts[3], &counts[4]);
            forced_row = k >= 1 && row >= 1 && row <= N_MISSIONS;
            forced_counts = forced_row && k == 6;
            if (!forced_row) row = 0, rt_log("squad local: XCX_SQUAD_TASK %s: no row 1-%u, ignored", e, N_MISSIONS);
        }
        const char *mm = test_key("XCX_SQUAD_MINUTES");
        int mi = mm && *mm ? atoi(mm) : 0;
        if (mi > 0) minutes = (unsigned)mi, forced_minutes = 1;
        const char *fk = test_key("XCX_SQUAD_FAKE_KILLS");
        for (const char *q = fk; q && *q;) {
            int sl, n, used = 0;
            if (sscanf(q, "%d:%d%n", &sl, &n, &used) != 2) break;
            if (fk_count == 8) { rt_log("squad local: XCX_SQUAD_FAKE_KILLS: only the first 8 slots used"); break; }
            if (sl >= 1 && sl <= 5 && n > 0) fk_slot[fk_count] = sl, fk_n[fk_count++] = n;
            q += used;
            if (*q == ',') q++;
        }
    }
    if (squad_available()) {   // in a squad, checked every read: joining and leaving bump no setting
        static int synced;
        if (!synced) {   // off until a join, whatever xcx.ini says
            synced = 1;
            if (rt_patch_enabled(squad_set)) rt_log("squad local: patch set off until a squad is joined");
            rt_patch_switch(squad_set, 0);
        }
        int want = sim_owns(OPT_TASKS) && sim_online_joined();   // a co-op add-on that serves tasks has them
        if (want && !wanted) {
            rt_patch_switch(squad_set, 1);
            wanted = 1, done = 0, ended = 0, next_at = 0, loaded_at = 0;
            rt_log("squad local: on (in a squad; row %s, %s)", forced_row ? "forced" : "picked from the tables",
                   forced_minutes ? "forced time limit" : "the row's time limit");
        } else if (!want && wanted) {
            uint64_t M = find_m();
            uint32_t st = 0;
            if (M) memcpy(&st, (const uint8_t *)(uintptr_t)M + 0x18, 4);
            if (done && !ended && M && st == 2 && rt_world_loaded()) {   // end the running task while the patch set
                apply(c, M, 3, "turned off");                                 // still lets it, never during an unload
                log_m("off", M);
            }
            rt_patch_switch(squad_set, 0);
            wanted = 0, done = 0, ended = 0, next_at = 0;
            rt_log("squad local: off");
        }
    }
    if (!wanted) return;
    if (!rt_world_loaded()) { loaded_at = 0; return; }
    uint64_t now = now_ms();
    if (!loaded_at) loaded_at = now;
    uint64_t M = find_m();
    if (done && ended && next_at && now >= next_at) {   // the next task of the schedule
        done = 0, ended = 0, next_at = 0;
        loaded_at = now - 10000;
    }
    if (!done) {
        if (now - loaded_at < 10000 || !M) return;   // ten seconds after joining or loading
        done = 1;
        log_m("before", M);
        if (!read_row(c)) {   // try again in a minute
            ended = 1, next_at = now + 60000;
            rt_log("squad local: no mission row to start; trying again in a minute");
            return;
        }
        uint64_t t0 = now, t1 = t0 + (uint64_t)minutes * 60000u;
        t_start = t0, t_end = t1;
        uint32_t two = 2;
        memset(sess, 0, sizeof sess), memset(doc, 0, sizeof doc);
        memcpy(sess + 0x140, &two, 4);
        uint16_t r = (uint16_t)row;
        uint64_t inst = ++instance;
        memcpy(doc + 0x10, &r, 2), memcpy(doc + 0x18, &inst, 8), memcpy(doc + 0x28, &two, 4);
        for (int i = 0; i < 5; i++) memcpy(doc + 0x30 + 8 * i, &counts[i], 4);
        memcpy(doc + 0x60, &t0, 8), memcpy(doc + 0x68, &t1, 8);
        uint8_t *b = (uint8_t *)(uintptr_t)M;
        uint64_t sp = (uint64_t)(uintptr_t)sess, zero = 0;
        memcpy(b + 0xe8, &sp, 8), memcpy(b + 0xf0, &zero, 8);
        apply(c, M, 2, "start");
        log_m("after", M);
        contrib_at = 0, paid = 0, fk_next = now + 20000, log_at = now;
        return;
    }
    if (!M) return;
    uint8_t *b = (uint8_t *)(uintptr_t)M;
    uint32_t st;
    memcpy(&st, b + 0x18, 4);
    if (st == 2) {   // the panel's clock: times relative to now (see the top)
        int64_t rs = (int64_t)t_start - (int64_t)now, re = (int64_t)t_end - (int64_t)now;
        memcpy(b + 0xd0, &rs, 8), memcpy(b + 0xd8, &re, 8);
    }
    if (!ended && st == 2) {
        if (own_sum(M)) {   // acknowledge: own counts off the document's remaining counts, then apply
            uint64_t e8;
            memcpy(&e8, b + 0xe8, 8);
            for (int i = 0; i < 5 && e8; i++) {   // taken and zeroed in one step: a count landing meanwhile stays
                uint32_t *o = (uint32_t *)(uintptr_t)(e8 + 0x1bc + 8 * i), d;
                uint32_t v = __atomic_exchange_n(o, 0u, __ATOMIC_ACQ_REL);
                memcpy(&d, doc + 0x30 + 8 * i, 4);
                d = v >= d ? 0 : d - v;
                memcpy(doc + 0x30 + 8 * i, &d, 4);
            }
            apply(c, M, 2, "own counts acknowledged");
            log_m("counted", M);
        }
        // squad mates online chip in every half minute (sim_roster.c): their counts come off the document's
        // remaining counts, as the server's totals would, then the document is applied again
        if (!contrib_at) contrib_at = now;
        else if (now - contrib_at >= 30000) {
            double dt = (double)(now - contrib_at) / 1000.0;
            contrib_at = now;
            unsigned left[5], add[5];
            for (int i = 0; i < 5; i++) memcpy(&left[i], doc + 0x30 + 8 * i, 4);
            if (sim_roster_contribute(dt, instance, left, kinds, tough, add)) {
                for (int i = 0; i < 5; i++) {
                    uint32_t d = left[i] - (add[i] < left[i] ? add[i] : left[i]);
                    memcpy(doc + 0x30 + 8 * i, &d, 4);
                }
                apply(c, M, 2, "squad mates");
                log_m("squad mates", M);
            }
        }
        uint32_t ncl, on = 0;
        memcpy(&ncl, b + 0xcc, 4);
        for (int i = 0; i < 5; i++) on += b[0x34 + 0x16 * i] != 0;
        // the bonuses the server paid online, once each: a target cleared (by anyone), then all five
        for (int i = 0; i < 5; i++)
            if (b[0x34 + 0x16 * i] && b[0x34 + 0x16 * i + 2] && !(paid >> i & 1)) {
                paid |= 1u << i;
                tickets(c, bonus_one, "target cleared");
            }
        if (on && ncl >= on && !(paid >> 5 & 1)) {
            paid |= 1u << 5;
            tickets(c, bonus_all, "all five cleared");
        }
        if (on && ncl >= on) {
            ended = 1;
            apply(c, M, 3, "all tasks cleared");
            log_m("complete", M);
            next_at = t_end;   // the rest of the hour is free
        }
    }
    if (!ended && now >= t_end) {
        ended = 1;
        apply(c, M, 3, "time up");
        log_m("ended", M);
        next_at = now + 5000;   // the next one at once (after the end banner)
    }
    if (fk_i < fk_count && st == 2 && now >= fk_next) {   // from 20 s after the start, one a second
        fk_next = now + 1000;
        const RtLoaded *m = ldr_module(0);
        Cpu saved = *c;
        rt_call(c, m->base + COUNT_FN, 3, M, (uint64_t)fk_slot[fk_i], (uint64_t)3);
        *c = saved;
        rt_log("squad local: fake kill: slot %d (%d of %d)", fk_slot[fk_i], fk_done_n + 1, fk_n[fk_i]);
        if (++fk_done_n >= fk_n[fk_i]) fk_i++, fk_done_n = 0;
        log_m("fake", M);
    }
    if (now - log_at >= 60000) log_at = now, log_m("now", M);   // once a minute
}
