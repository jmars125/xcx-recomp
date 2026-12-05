// Dev grant (test hook): gives a loaded save what a mission's event scripts would give, through the game's own
// functions (XCX_DEV_GRANT=<file>), so a test that needs a Skell, Skell flight or an item can start from any save.
// A test key (runtime/cfg_rows/test_game_state.inc, docs/testing.md): environment only, no xcx.ini key, no menu
// entry. XCX DE 2.0.0 only: it runs from the frame update hook that recomp/dev_warp.py adds for that build alone.
//
// It changes the running game only. Nothing here writes a file; what it grants reaches a save only when the game
// saves (a plan's or the player's own save), which is how a test makes a save that has a Skell. tools/run_game.py runs
// on a copy of the profile, so the player's own saves are never touched.
//
// The file has one grant per line, run in order; '#' starts a comment. Each calls the function behind a script native,
// the way the event scripts reach it, and is checked by what the game reports or holds afterwards:
//   skell <preset> [owner] [fill]  doll.present's work (main+0x3e0d70: owner, DEF_DlList row, fill): builds a Skell from
//                                  the preset row, puts it in the first free hangar slot and assigns it to the owner
//                                  (0 = Cross, as every script passes); fill 1 (the default) tops up its fuel, 0 not. Checked:
//                                  the call's result and one more hangar record in use (60 at most).
//   item <type> <id> [count]       fld.addItem's per-item call (main+0x13f594: type, id, result, notify), count times
//                                  (1 to 999), without the pick-up notice. Checked: the call's result, each time.
//   status <NAME> <id> <value>     evt_status.set's work (main+0x3025a0: name, id, value -> 1 when done): the named
//                                  setters the event scripts use, such as MONEY, ITM_PRECIOUS or RELATE (capitals,
//                                  digits and _). Logged: the setter's result (1 done, 0 it asked to be called again);
//                                  it says done for a name it does not have too, so a test checks the state it sets
//                                  (XCX_SAVE_META).
//   flight                         Skell flight: 1-bit flag 35344 set through the game's flag setter (main+0xc94a0: bits,
//                                  index, value, notify; what fld.setFlag1 calls), as the field script does after the
//                                  story gives flight. Checked: the flag read back from the store.
//   ride <jump id> [mode]          fld.reqMapJumpAndRideDoll's call (main+0x131358: jump id, mode; 1 when not given): a
//                                  map jump that lands the player seated in their Skell (jump 1000 lands in the
//                                  Hangar). Checked: the field goes down for the load and comes back (asked once more
//                                  when no load starts within DOWN_MS); the grants after it wait for that.
// Flags, mission states and the story value are XCX_DEV_STATE's (runtime/dev_state.c); a test can use both files.
//
// When: once per run, after the first save load, once the player has been in the field for READY_MS (as dev_warp.c
// waits); the calls run on the game thread from the frame update hook (dev_warp.c rt_dev_warp_frame, behind
// TEST_HOOKS_ON()), at most FRAME_CALLS of the game's calls a frame. From the start of the list to its end (a ride
// landed included) dev_warp's requests are held (dev_warp_hold), so a plan's warp or jump waits and no move meets a
// grant. Loading a save again in the same run does not repeat them, so a save made after the grants and loaded again
// shows what the save kept. Each grant is logged with its check.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cpu.h"
#include "dev_warp.h"
#include "flag_store.h"
#include "host.h"
#include "platform/platform.h"
#include "test_hooks.h"

#define MAIN 0x7000000000ull
#define F_PRESENT (MAIN + 0x3e0d70)     // (owner, preset, fill) -> 1 when a Skell was added
#define F_ADD_ITEM (MAIN + 0x13f594)    // (type, id, u32 *result, notify) -> 1 when added
#define F_RIDE (MAIN + 0x131358)        // (jump id, mode)
#define F_STATUS_SET (MAIN + 0x3025a0)  // (const char *name, id, value) -> 1 when done
#define F_FLAG_SET (MAIN + 0xc94a0)     // (bits, index, value, notify)
#define FLIGHT_FLAG 35344u              // 1-bit: Skells can fly
#define HANGAR 0xC35Cu                  // game data + this: the Skell hangar, HANGAR_SLOTS records of HANGAR_REC bytes;
#define HANGAR_SLOTS 60u                // a record is in use when its model name (+0xC) is set
#define HANGAR_REC 0x400u
#define POLL_MS 50
#define READY_MS 3000     // the player in the field this long after a load before the grants (dev_warp.c's wait)
#define RIDE_MS 30000     // a ride's load gives up after this (a plan line waits up to 60 s for the grants)
#define DOWN_MS 10000     // ... and asks once more when no load has started by then
#define MAX_GRANTS 512
#define FRAME_CALLS 256   // game calls per frame at most (one item line of up to 999 runs whole)

enum { G_SKELL = 1, G_ITEM, G_STATUS, G_FLIGHT, G_RIDE };
typedef struct { int kind; uint32_t a, b, c; char name[24]; } Grant;

static Grant grants[MAX_GRANTS];
static int ngrants, next_grant;
static char file[1024];
// go: the thread sets it once the field is ready; the frame hook runs grants until the list ends (0) or a ride waits
// for its load (0, riding 1: the thread sets go again once the field is back).
static volatile int go, riding;
static int holding;   // the thread holds dev_warp's requests for the whole list (0: XCX_DEV_WARP is set, rides left out)

static int rd(uint64_t a, void *out, uint64_t n) { return a && a < RT_ADDRESS_LIMIT && plat_mem_read(a, out, n); }

static uint64_t rd64(uint64_t a) {
    uint64_t v = 0;
    return rd(a, &v, 8) ? v : 0;
}

static int field_up(void) {
    float p[3];
    return dev_warp_player_pos(p) && dev_warp_zone();
}

// A whole number, decimal or 0x hex, up to 32 bits; no sign (a leading 0 is not octal).
static int number(const char *s, uint32_t *out) {
    char *end;
    int hex = s[0] == '0' && (s[1] == 'x' || s[1] == 'X');
    const char *d = hex ? s + 2 : s;
    if (hex && d[0] == '0' && (d[1] == 'x' || d[1] == 'X')) return 0;   // strtoull would take a second 0x
    if (*d < '0' || *d > '9') {
        if (!hex || !((*d >= 'a' && *d <= 'f') || (*d >= 'A' && *d <= 'F'))) return 0;
    }
    unsigned long long v = strtoull(d, &end, hex ? 16 : 10);
    if (*end || v > 0xFFFFFFFFull) return 0;
    *out = (uint32_t)v;
    return 1;
}

// A named setter's name as the game's table writes them: capitals, digits and _, up to 23 characters.
static int name_ok(const char *s) {
    size_t n = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
    return n && !s[n] && n < sizeof grants[0].name;
}

static int parse(const char *path) {
    uint64_t size = 0;
    char *s = (char *)plat_file_read(path, &size);   // with a NUL after the last byte
    if (!s) return rt_log("dev_grant: cannot read %s", path), 0;
    int line_no = 0, bad = 0;
    char *start = s;
    if ((uint8_t)s[0] == 0xEF && (uint8_t)s[1] == 0xBB && (uint8_t)s[2] == 0xBF) start += 3;   // a UTF-8 BOM
    for (char *line = start, *next; line && *line; line = next) {
        next = strchr(line, '\n');
        if (next) *next++ = 0;
        line_no++;
        char *hash = strchr(line, '#');
        if (hash) *hash = 0;
        size_t len = strlen(line);
        while (len && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t')) line[--len] = 0;
        char copy[512], *tok[5], *save = NULL;
        snprintf(copy, sizeof copy, "%s", line);
        int n = 0;
        for (char *t = strtok_r(copy, " \t\r", &save); t; t = strtok_r(NULL, " \t\r", &save)) {
            if (n == 5) {   // more words than any line has
                n = 6;
                break;
            }
            tok[n++] = t;
        }
        if (!n) continue;
        // the numbers after the word (after the name for status); any that is not one fails the line
        uint32_t v[3] = {0};
        int first = !strcmp(tok[0], "status") ? 2 : 1, nums = n > 5 ? -1 : n - first, ok = nums >= 0 && nums <= 3;
        for (int i = 0; ok && i < nums; i++) ok = number(tok[first + i], &v[i]);
        Grant g = {0};
        if (!ok || strlen(line) >= sizeof copy) {
            // not understood
        } else if (!strcmp(tok[0], "status") && nums == 2 && name_ok(tok[1])) {
            g = (Grant){G_STATUS, v[0], v[1]};
            snprintf(g.name, sizeof g.name, "%s", tok[1]);
        } else if (!strcmp(tok[0], "skell") && nums >= 1 && v[0] && v[0] <= 0xFFFF && (nums < 2 || v[1] <= 22) &&
                   (nums < 3 || v[2] <= 1)) {
            g = (Grant){G_SKELL, v[0], v[1], nums >= 3 ? v[2] : 1};
        } else if (!strcmp(tok[0], "item") && nums >= 2 && v[0] <= 0xFF && v[1] && v[1] <= 0xFFFF &&
                   (nums < 3 || (v[2] && v[2] <= 999))) {
            g = (Grant){G_ITEM, v[0], v[1], nums >= 3 ? v[2] : 1};
        } else if (!strcmp(tok[0], "flight") && !nums) {
            g = (Grant){G_FLIGHT};
        } else if (!strcmp(tok[0], "ride") && (nums == 1 || nums == 2) && v[0] && v[0] <= 0xFFFF &&
                   (nums < 2 || (v[1] && v[1] <= 0xFF))) {
            g = (Grant){G_RIDE, v[0], nums == 2 ? v[1] : 1};
        }
        if (!g.kind) {
            rt_log("dev_grant: %s:%d: not understood: %s", path, line_no, line);
            bad++;
            continue;
        }
        if (ngrants == MAX_GRANTS) {
            rt_log("dev_grant: %s: more than %d grants, the rest are left out", path, MAX_GRANTS);
            break;
        }
        grants[ngrants++] = g;
    }
    free(s);
    rt_log("dev_grant: %s: %d grants%s", path, ngrants, bad ? ", some lines not understood" : "");
    return ngrants > 0;
}

static uint64_t scratch(void) {   // guest memory for a call's name or result; process lifetime
    static uint64_t b;
    if (!b) b = (uint64_t)(uintptr_t)mem_kernel_alloc(0x40, 16);
    return b;
}

// Hangar records in use, or -1 when the game data cannot be read.
static int skells_owned(void) {
    uint64_t gd = rd64(MAIN + GAME_DATA);
    if (!gd) return -1;
    int n = 0;
    for (uint32_t k = 0; k < HANGAR_SLOTS; k++) {
        uint8_t name0;
        if (!rd(gd + HANGAR + (uint64_t)k * HANGAR_REC + 0xC, &name0, 1)) return -1;
        n += name0 != 0;
    }
    return n;
}

// A 1-bit value of the flag store, or -1 when the store cannot be read (flag_store.h).
static int flag1(uint32_t index) {
    uint32_t word = 0;
    uint64_t store = rd64(rd64(rd64(MAIN + STORE_PTR) + 8));
    if (!store || !rd(store + (index / 32) * 4u, &word, 4)) return -1;
    return (int)(word >> (index % 32) & 1);
}

static void grant_one(Cpu *c, const Grant *g) {
    if (g->kind == G_SKELL) {
        int before = skells_owned();
        uint32_t r = (uint32_t)rt_call(c, F_PRESENT, 3, (uint64_t)g->b, (uint64_t)g->a, (uint64_t)g->c);
        int after = skells_owned();
        int ok = (r & 1) && before >= 0 && after == before + 1;
        rt_log("dev_grant: skell %u (owner %u%s): %s (the game says %u; hangar %d -> %d of %u)", g->a, g->b,
               g->c ? ", fuel filled" : "", ok ? "added" : "NOT added", r & 1, before, after, HANGAR_SLOTS);
    } else if (g->kind == G_ITEM) {
        uint64_t res = scratch();
        uint32_t added = 0;
        for (uint32_t k = 0; res && k < g->c; k++) {
            ST32(res, 0u);
            added += (uint32_t)(rt_call(c, F_ADD_ITEM, 4, (uint64_t)g->a, (uint64_t)g->b, res, 0ull) & 1);
        }
        rt_log("dev_grant: item type %u id %u: %s, %u of %u added", g->a, g->b, added == g->c ? "added" : "NOT all added",
               added, g->c);
    } else if (g->kind == G_STATUS) {
        uint64_t buf = scratch();
        if (!buf) {
            rt_log("dev_grant: status %s %u %u: NOT done (no guest memory for the name)", g->name, g->a, g->b);
            return;
        }
        memcpy((void *)(uintptr_t)buf, g->name, sizeof g->name);
        uint32_t r = (uint32_t)rt_call(c, F_STATUS_SET, 3, buf, (uint64_t)g->a, (uint64_t)g->b);
        rt_log("dev_grant: status %s %u %u: %s", g->name, g->a, g->b,
               r & 1 ? "done (the setter's word)" : "NOT done (the setter asked to be called again)");
    } else if (g->kind == G_FLIGHT) {
        int before = flag1(FLIGHT_FLAG);
        rt_call(c, F_FLAG_SET, 4, 1ull, (uint64_t)FLIGHT_FLAG, 1ull, 1ull);
        int after = flag1(FLIGHT_FLAG);
        rt_log("dev_grant: flight: flag 1:%u %d -> %d, %s", FLIGHT_FLAG, before, after,
               after == 1 ? "Skells can fly" : "NOT set");
    } else if (g->kind == G_RIDE) {
        rt_call(c, F_RIDE, 2, (uint64_t)g->a, (uint64_t)g->b);
        rt_log("dev_grant: ride: map jump %u, mode %u asked for; waiting for the load", g->a, g->b);
    }
}

// Called from the game's frame update hook (dev_warp.c rt_dev_warp_frame), behind TEST_HOOKS_ON(). Everything the
// game's functions may change is put back for the update.
void dev_grant_frame(Cpu *c) {
    if (!__atomic_load_n(&go, __ATOMIC_ACQUIRE)) return;
    uint64_t x[19], lr = c->x[30];
    __uint128_t v[32];
    memcpy(x, c->x, sizeof x);
    memcpy(v, c->v, sizeof v);
    int wait = 0;
    uint32_t calls = 0;   // the game's functions called this frame: a long list goes on over the next frames
    while (next_grant < ngrants && !wait && calls < FRAME_CALLS) {
        const Grant *g = &grants[next_grant++];
        calls += g->kind == G_ITEM ? g->c : 1;
        if (g->kind == G_RIDE && !holding) {   // no warp may meet the ride's map jump
            rt_log("dev_grant: ride %u: XCX_DEV_WARP is set (its warp after the load would meet it), ride left out",
                   g->a);
            continue;
        }
        grant_one(c, g);
        wait = g->kind == G_RIDE;
    }
    memcpy(c->x, x, sizeof x);
    memcpy(c->v, v, sizeof v);
    c->x[30] = lr;
    if (!wait && next_grant < ngrants) return;   // more next frame
    if (wait) __atomic_store_n(&riding, 1, __ATOMIC_RELEASE);
    else rt_log("dev_grant: %d grants of %s done", ngrants, file);
    __atomic_store_n(&go, 0, __ATOMIC_RELEASE);
}

// Waits until the field has been up for READY_MS; with away set, first until it has gone (a load). 0 after limit_ms.
static int wait_field(int away, uint64_t limit_ms) {
    uint64_t start = plat_now_ms(), ready_since = 0;
    for (;; plat_sleep_ms(POLL_MS)) {
        uint64_t now = plat_now_ms();
        if (limit_ms && now - start >= limit_ms) return 0;
        int up = field_up();
        if (away) {
            if (!up) away = 0;
            continue;
        }
        if (!up) ready_since = 0;
        else if (!ready_since) ready_since = now;
        else if (now - ready_since >= READY_MS) return 1;
    }
}

// The list, from the frame hook, a ride's load at a time.
static void run_list(void) {
    for (int again = 0;;) {
        __atomic_store_n(&go, 1, __ATOMIC_RELEASE);
        while (__atomic_load_n(&go, __ATOMIC_ACQUIRE)) plat_sleep_ms(POLL_MS);
        if (!__atomic_exchange_n(&riding, 0, __ATOMIC_ACQ_REL)) return;
        uint64_t asked = plat_now_ms();
        // A load starts within a second of the jump. Once in 14 rides (PC B) the game took the call and started none;
        // the field stayed as it was: ask once more.
        int down = 0;
        while (!(down = !field_up()) && plat_now_ms() - asked < DOWN_MS) plat_sleep_ms(POLL_MS);
        if (!down && !again && !(down = !field_up())) {   // looked at once more: a load that starts just now is this one
            rt_log("dev_grant: ride: the game started no load within %d s (zone %u); asked again", DOWN_MS / 1000,
                   dev_warp_zone());
            again = 1, next_grant--;   // go is 0: the frame hook runs the ride again once go is set
            continue;
        }
        again = 0;
        if (!down) {
            rt_log("dev_grant: ride: NOT landed: the game started no load, asked twice; the grants after it are left out");
            return;
        }
        if (!wait_field(0, RIDE_MS)) {
            rt_log("dev_grant: ride: NOT landed: the field was not back within %d s; the grants after it are left out",
                   RIDE_MS / 1000);
            return;
        }
        rt_log("dev_grant: ride: landed in zone %u, %.1f s after the jump", dev_warp_zone(),
               (plat_now_ms() - asked) / 1000.0);
        if (next_grant >= ngrants) {
            rt_log("dev_grant: %d grants of %s done", ngrants, file);
            return;
        }
    }
}

static void grant_thread(void *arg) {
    (void)arg;
    // The field up and no move of dev_warp's under way, then its requests held until the list is done (a plan's warp,
    // jump or spot waits), so no move meets a grant or a ride's map jump.
    int h;
    for (;;) {
        wait_field(0, 0);
        if ((h = dev_warp_hold())) break;
        plat_sleep_ms(POLL_MS);   // a warp asked for meanwhile: let it land, then the field again
    }
    holding = h > 0;
    rt_log("dev_grant: the field is up (zone %u), granting%s", dev_warp_zone(),
           holding ? "" : " (XCX_DEV_WARP is set: its warps are not held, rides are left out)");
    run_list();
    if (holding) dev_warp_release();
}

void test_dev_grant_init(void) {
    const char *f = test_key("XCX_DEV_GRANT");
    if (!f || !*f || !strcmp(f, "0")) return;
    if (!dev_warp_available()) {
        rt_log("dev_grant: XCX_DEV_GRANT needs the 2.0.0 game, ignored");
        return;
    }
    if (strlen(f) >= sizeof file) {
        rt_log("dev_grant: the XCX_DEV_GRANT path is over %d characters, ignored", (int)sizeof file - 1);
        return;
    }
    snprintf(file, sizeof file, "%s", f);
    if (!parse(file)) return;
    if (!plat_thread_spawn(grant_thread, NULL, "dev_grant", 0)) rt_log("dev_grant: no thread, nothing granted");
}
