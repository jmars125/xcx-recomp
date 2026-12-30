// Target Lines, the mod target-lines (its folder: docs/mod-folders.md): on or off is the mod's switch, and its choice "arcs"
// is on_you | enemies | all. XCX_TARGET_LINES (off or one of those) in the environment overrides both. While the party fights, an arc
// from each fighter to its current target, colored by side, so a crowded fight reads at a glance; on_you shows only
// the enemies whose target is the character the player controls (or the Skell they pilot), enemies every enemy's arc and none
// of the party's (the party's short arcs beside their target can read as busy). This file picks the arcs from the
// fighters battle_actors.c reads; target_arcs.c gives them their shape and vk_lines.c draws them under the game's
// interface, with the scene camera from scene_camera.c. No game code is called; off reads nothing. XCX DE 2.0.0 only.
#include "battle_actors.h"
#include "host.h"
#include "mod_switch.h"
#include "platform/platform.h"
#include "target_lines.h"
#include <string.h>

#define MAIN 0x7000000000ull

int rt_target_lines_available(void) { return battle_actors_available(); }

// 0 off, 1 on_you, 2 enemies, 3 all; the choice is read again only when a mod's choice changed
int rt_target_lines_mode(void) {
#define ARCS "on_you|enemies|all"
    static ModSwitch mod = {.feature = "target-lines", .env = "XCX_TARGET_LINES", .on_words = ARCS};
    static uint32_t ver;
    static int arcs;   // 0: not read yet
    if (!rt_target_lines_available() || !mod_switch_on(&mod)) return 0;
    const uint32_t now = mod_switch_choices_version();   // before the choice: a change in between is read at the next call
    if (!arcs || now != ver) {
        char v[16];
        mod_switch_choice(&mod, "arcs", mod.env, ARCS, "all", v, sizeof v);
        ver = now, arcs = !strcmp(v, "on_you") ? 1 : !strcmp(v, "enemies") ? 2 : 3;
    }
    return arcs;
}

// The player presses attack: the game marks their character as fighting at once, while the enemy it goes for stays out
// of the fight until it is reached or notices (1.8 s from 30 m in a test boot). That enemy, so the player's arc shows
// from the press on; 0 when the target is not an enemy, or has left a fight the player was still in (it fell).
static struct { uint32_t h; int enemy, fought; } early;   // the leader's target; kept while they fight
static int early_target(uint32_t h, BattleActor *out) {
    if (h != early.h) {
        static BattleActor all[512];
        early.h = h, early.enemy = early.fought = 0;
        const int n = h ? battle_actors(all, 512, 0) : 0;   // once a target: which side it is on
        for (int i = 0; i < n; i++) if (all[i].handle == h) early.enemy = all[i].side == ACTOR_ENEMY;
    }
    if (!early.enemy || !battle_actor_read(h, ACTOR_ENEMY, out)) return 0;
    early.fought |= out->fighting;
    return out->fighting || !early.fought;
}

// Whether the arcs may show now: the mod is on and the player's own character fights (a few reads, so
// vk_lines.c can ask every frame whether to draw at all). One thread only: the one that prepares the draws.
int rt_target_lines_live(void) {
    if (!rt_target_lines_mode()) return 0;
    if (battle_actor_fights(battle_actor_leader())) return 1;
    memset(&early, 0, sizeof early);   // the next fight starts afresh, also with the enemy of this one
    return 0;
}

// The arcs to draw now: party and enemies in this fight with a target that is in it too (mode 3), only the enemies
// (mode 2), or only enemies whose target is the leader (mode 1). The leader's own target counts from the attack on.
// Returns the count (at most max); 0 outside fights, with the mod off, or while a cutscene or movie plays. One
// thread only, as rt_target_lines_live (the fighters are kept).
int rt_target_lines(int mode, RtTargetLine *out, int max) {
    // Finding the fighters reads every loaded actor (about 45 near a fight: about 47 us), so it runs every WALK_NS and
    // the frames between read only the ones found. A fighter that joins shows from the next walk, inside the arc's
    // 1.2 s draw-on. Someone who boards or leaves a Skell fights on as another actor, which the last walk may not have
    // seen fighting: then the walk runs at once, or their arc would fade out and draw itself again.
    const uint64_t WALK_NS = 250000000ull;
    enum { MAXF = 96 };
    static BattleActor found[MAXF];   // the last walk's
    static int nfound, told_full;
    static uint64_t walk_ns;
    static uint32_t in_use[BATTLE_PARTY];   // at the last walk: who of each member and their Skell is in use
    if (mode <= 0 || max <= 0) return 0;
    if (movie_playing()) return 0;
    uint32_t event = 0;   // the game's event state: 2 or more while a cutscene plays (frame_rate.c xcx_cutscene)
    if (plat_mem_read(MAIN + 0x1fefaf4, &event, 4) && event >= 2) return 0;
    // the lines are battle HUD: only while the player's own character fights (a few reads outside fights)
    const uint64_t leader = battle_actor_leader(), now = plat_now_ns();
    if (!battle_actor_fights(leader)) return nfound = 0, 0;
    BattlePilot pilot[BATTLE_PARTY];
    const int np = battle_actor_pilots(pilot);
    uint32_t used[BATTLE_PARTY] = {0};
    for (int p = 0; p < np; p++) used[p] = pilot[p].used;
    BattleActor f[MAXF];
    int nf;
    if (!nfound || now - walk_ns >= WALK_NS || memcmp(used, in_use, sizeof used)) {
        memcpy(in_use, used, sizeof used);
        nf = nfound = battle_actors(found, MAXF, 1), walk_ns = now;
        memcpy(f, found, (size_t)nf * sizeof f[0]);
    } else nf = battle_actors_refresh(found, nfound, f);
    if (nf == MAXF && !told_full)
        told_full = 1, rt_log("target lines: %d fighters at once, the most it keeps; any more get no arc", MAXF);
    int me = 0, its = 0;
    while (me < nf && f[me].act != leader) me++;
    while (me < nf && its < nf && f[its].handle != f[me].target) its++;
    BattleActor t;   // asked in every mode, so a change to All in a fight knows whether the target fought
    if (me < nf && early_target(f[me].target, &t) && mode == 3 && its == nf && nf < MAXF) f[nf++] = t;
    // a member and their Skell have one arc, from the one in use; an attack on the pilot inside is one on the Skell
    for (int i = 0; i < nf; i++)
        for (int p = 0; p < np; p++) {
            if (f[i].handle == pilot[p].idle) f[i].target = 0;
            if (pilot[p].seated && f[i].target == pilot[p].idle) f[i].target = pilot[p].used;
        }
    float body[MAXF][3];   // read for the fighters an arc joins
    uint8_t have[MAXF] = {0};
    int n = 0;
    for (int i = 0; i < nf && n < max; i++) {
        if (!f[i].target || !f[i].fighting) continue;   // the early target has no arc of its own yet
        int j = 0;
        while (j < nf && f[j].handle != f[i].target) j++;
        if (j == nf || j == i) continue;   // the target is not in this fight (or is itself)
        int enemy = f[i].side == ACTOR_ENEMY, on_you = enemy && f[j].act == leader;
        if ((mode == 1 && !on_you) || (mode == 2 && !enemy)) continue;
        if (!have[i]) battle_actor_body(&f[i], body[i]), have[i] = 1;
        if (!have[j]) battle_actor_body(&f[j], body[j]), have[j] = 1;
        RtTargetLine *l = &out[n++];
        memcpy(l->from, body[i], sizeof l->from), memcpy(l->to, body[j], sizeof l->to);
        l->from_feet = f[i].pos[1], l->to_feet = f[j].pos[1];
        l->kind = on_you ? RT_TL_ON_YOU : enemy ? RT_TL_ENEMY : RT_TL_PARTY;
        l->from_id = f[i].handle, l->to_id = f[j].handle;
        // an arc ends at the body part its fighter goes for (for the player, where the HUD's reticle is); at the chest
        // when the target has no parts or the part cannot be read (battle_actor_part)
        l->to_part = battle_actor_part(&f[i], &f[j], l->to);
    }
    return n;
}
