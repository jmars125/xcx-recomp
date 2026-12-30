// Test hooks: the plan lines that change the player's avatar while the game runs, so one run can picture several faces,
// hairstyles, facial hair styles and values of the player's (docs/testing.md, "Test plans").
//
//   face <0..6>                the player's record names that base face of its own gender, and the game copies the record
//                              into the player's party member again, as it does when the world starts. The head on screen
//                              is still the old one: a model built after this shows the face, so a plan jumps to another
//                              zone and back.
//   facialhair <m> <b>         Mustache style m and Beard style b (0 none) on the player's model, in place of the picks
//                              file's line. Needs the facial hair head mod and a build with its hooks
//                              (docs/character-creator-beards.md).
//   hair <ResourceID>          in the creator's Hair tab, on the Style category: picks that hairstyle through the game's own
//                              pick handler, as the A button does on its picture.
//   modify hair <size> <x> <y> <z> <tilt>
//                              the player's own values for the hairstyle and face the avatar has now, in the creator or the
//                              field (runtime/creator_fit.h has the units). They go to the profile's creator-fit.txt like
//                              any others; 100 0 0 0 0 takes them out again.
//   modify mustache|beard <size> <x> <y> <z> <tilt>
//                              the same for the Mustache or Beard style the avatar has now. They show on a head of the
//                              facial hair head mod.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avatar_beard.h"
#include "avatar_hair.h"
#include "avatar_record.h"
#include "creator_fit.h"
#include "creator_ui.h"
#include "dev_warp.h"
#include "flag_store.h"
#include "host.h"
#include "romfs_mods.h"
#include "test_hooks.h"

#define MAIN_BASE 0x7000000000ull
// (party slot): copies the record of the member in that slot into the member, the copy its field model is built from.
// The game runs it for the four slots when the world starts and not on a map jump.
#define F_APPLY_MEMBER (MAIN_BASE + 0x17b8a4)
// (creator's UI, category kind): the Hair tab's pick, which reads the item under the grid's cursor.
#define F_PICK (MAIN_BASE + 0x778b90)
#define PICK_STYLE 6

enum { ASK_NONE, ASK_WAITING, ASK_DONE, ASK_REFUSED };
static int apply, pick;     // atomic: the plan line asks, the game's frame update makes the call
static uint32_t pick_res;   // the hairstyle asked for, written before pick

// A non-negative number of at most 3 digits at *s, then blanks; -1 when there is none.
static int number(const char **s) {
    const char *p = *s;
    int n = 0, digits = 0;
    while (*p >= '0' && *p <= '9' && digits < 3) n = n * 10 + (*p++ - '0'), digits++;
    if (!digits || (*p && *p != ' ' && *p != '\t')) return -1;
    while (*p == ' ' || *p == '\t') p++;
    *s = p;
    return n;
}

// From the game's frame update (dev_warp.c rt_dev_warp_frame), behind TEST_HOOKS_ON(). Everything the game's functions
// may change is put back for the update.
void test_avatar_frame(Cpu *c) {
    int applying = __atomic_load_n(&apply, __ATOMIC_ACQUIRE) == ASK_WAITING, picking = __atomic_load_n(&pick, __ATOMIC_ACQUIRE) == ASK_WAITING;
    if (!applying && !picking) return;
    uint64_t x[19], lr = c->x[30];
    __uint128_t v[32];
    memcpy(x, c->x, sizeof x);
    memcpy(v, c->v, sizeof v);
    if (applying) rt_call(c, F_APPLY_MEMBER, 1, 0ull);   // slot 0: the player, who always leads the party
    uint64_t ui = picking ? creator_ui() : 0;
    int found = ui && avatar_hair_test_cursor(ui, pick_res);
    if (found) rt_call(c, F_PICK, 2, ui, (uint64_t)PICK_STYLE);
    memcpy(c->x, x, sizeof x);
    memcpy(c->v, v, sizeof v);
    c->x[30] = lr;
    if (applying) __atomic_store_n(&apply, ASK_DONE, __ATOMIC_RELEASE);
    if (picking) __atomic_store_n(&pick, found ? ASK_DONE : ASK_REFUSED, __ATOMIC_RELEASE);
}

static int line_face(const char *args, uint64_t frame) {
    (void)frame;
    // The line waits for the game thread, so a warp on the next line builds the model from the new copy.
    int asked = __atomic_load_n(&apply, __ATOMIC_ACQUIRE);
    if (asked == ASK_WAITING) return -1;
    if (asked == ASK_DONE) {
        __atomic_store_n(&apply, ASK_NONE, __ATOMIC_RELEASE);
        rt_log("menu: test face %.40s: the party member took the record; the next model built shows it", args);
        return 0;
    }
    const char *p = args;
    int n = number(&p);
    if (n < 0 || n >= BASE_FACES || *p) {
        rt_log("menu: test face %.40s: not a base face (0-%d)", args, BASE_FACES - 1);
        return 0;
    }
    // The game's function reads the party member without a look whether there is one: only with the player in the field.
    float here[3];
    uint64_t gd = dev_warp_available() && dev_warp_player_pos(here) ? LD64(MAIN_BASE + GAME_DATA) : 0;
    if (!gd) {
        rt_log("menu: test face %d: NOT set (%s)", n, dev_warp_available() ? "no player in the field" : "the 2.0.0 game only");
        return 0;
    }
    uint64_t at = gd + GD_PLAYER_RECORD + RECORD_FACE;
    uint32_t was = LD16(at);
    uint32_t first = was - MALE_FACE_ROW < BASE_FACES     ? MALE_FACE_ROW
                     : was - FEMALE_FACE_ROW < BASE_FACES ? FEMALE_FACE_ROW
                                                          : 0;
    if (!first) {
        rt_log("menu: test face %d: NOT set (the record's face row %u is no base face)", n, was);
        return 0;
    }
    ST16(at, first + (uint32_t)n);
    rt_log("menu: test face %d: the player's record names face row %u (was %u)", n, first + (uint32_t)n, was);
    __atomic_store_n(&apply, ASK_WAITING, __ATOMIC_RELEASE);
    return -1;
}

static int line_facialhair(const char *args, uint64_t frame) {
    (void)frame;
    const char *p = args;
    int m = number(&p), b = m < 0 ? -1 : number(&p);
    if (b < 0 || *p) {
        rt_log("menu: test facialhair %.40s: not <Mustache style> <Beard style>", args);
        return 0;
    }
    int redrawn;
    if (!avatar_beard_hooks_built()) {
        rt_log("menu: test facialhair %d %d: NOT set (this build has no facial hair hooks)", m, b);
    } else if (!avatar_beard_test_styles((unsigned)m, (unsigned)b, &redrawn)) {
        rt_log("menu: test facialhair %d %d: NOT set (no facial hair head mod on, or it has fewer styles)", m, b);
    } else {
        rt_log("menu: test facialhair %d %d: set, %d of the player's models redraw it", m, b, redrawn);
    }
    return 0;
}

static int line_hair(const char *args, uint64_t frame) {
    (void)frame;
    int asked = __atomic_load_n(&pick, __ATOMIC_ACQUIRE);
    if (asked == ASK_WAITING) return -1;
    if (asked != ASK_NONE) {
        __atomic_store_n(&pick, ASK_NONE, __ATOMIC_RELEASE);
        rt_log("menu: test hair %.40s: %s", args, asked == ASK_DONE ? "picked" : "NOT set (the creator's Style list is not open, or does not have it)");
        return 0;
    }
    const char *p = args;
    int n = number(&p);
    if (n < 0 || *p) {
        rt_log("menu: test hair %.40s: not a hairstyle's ResourceID", args);
        return 0;
    }
    if (!dev_warp_available() || !creator_ui()) {
        rt_log("menu: test hair %d: NOT set (%s)", n, dev_warp_available() ? "the creator is not open" : "the 2.0.0 game only");
        return 0;
    }
    pick_res = (uint32_t)n;
    __atomic_store_n(&pick, ASK_WAITING, __ATOMIC_RELEASE);
    return -1;
}

static int line_modify(const char *args, uint64_t frame) {
    (void)frame;
    char what[9];
    int size, x, y, z, tilt, end = 0;
    int got = sscanf(args, "%8s %4d %4d %4d %4d %4d %n", what, &size, &x, &y, &z, &tilt, &end);
    int hair = got == 6 && !strcmp(what, "hair"), beard = got == 6 && !strcmp(what, "beard"), mustache = got == 6 && !strcmp(what, "mustache");
    if (!(hair || beard || mustache) || args[end]) {
        rt_log("menu: test modify %.60s: not hair|mustache|beard <size> <x> <y> <z> <tilt>", args);
        return 0;
    }
    CreatorFit v = {(int16_t)size, (int16_t)x, (int16_t)y, (int16_t)z, (int16_t)tilt};
    uint32_t face, item, style[2], n[2];
    uint64_t styles = 0;
    int worn = hair ? avatar_hair_worn(&face, &item) : avatar_beard_worn(&face, style) && avatar_beard_installed(n, &styles);
    if (worn && !hair) worn = (item = style[beard]) != 0;
    if (!worn)
        rt_log("menu: test modify %.60s: NOT set (no avatar with %s)", args, hair ? "one of the creator's hairstyles" : "a style of the facial hair head mod");
    else if (!(hair ? creator_fit_put(face, item, v) : creator_fit_put_facial(face, beard, item, styles, v)))
        rt_log("menu: test modify %.60s: NOT set (outside the limits)", args);
    else
        rt_log("menu: test modify %.60s: set for %s %u on face %u", args, hair ? "hairstyle" : what, item, face);
    return 0;
}

// boot.c, behind TEST_HOOKS_ON().
void test_avatar_init(void) {
    test_plan_op("face", line_face);
    test_plan_op("facialhair", line_facialhair);
    test_plan_op("hair", line_hair);
    test_plan_op("modify", line_modify);
}
