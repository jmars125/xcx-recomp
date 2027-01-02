// runtime/game_party.c on a made-up save (tests/game_party_test.py): what it says of the characters, and that a row, slot or place there is
// none of, or no save in play, reads nothing.
#include "host.h"
#include <stdio.h>
static uint64_t object_at;
#undef LD64
#define LD64(a) ((a) == 0x7001DC1408ull ? object_at : (wrong++, 0))   // the pointer to the game data object is the only one read
static int wrong;
#include "../runtime/game_party.c"

static int fails, world = 1;
#define WANT(ok) do { if (!(ok)) fails++, printf("line %d: %s\n", __LINE__, #ok); } while (0)
int rt_world_loaded(void) { return world; }
int game_weapon_type(int weapon) { return weapon == 0x1234 ? 3 : weapon == 77 ? 9 : 0; }
const GameClass *game_class(int cls) {
    static const GameClass four = {"Four", 1, 10, {2, 8}, 1};
    return cls == 4 ? &four : NULL;
}

static uint8_t save[0x1B5DC + 8 * 8];   // the party's four places and what follows them
static uint8_t *who(int pc) { return save + 0xF8 + 0x7F8 * pc; }
static void w16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8); }

static void nothing(int pc) {
    int rank = 9;
    char name[64];
    WANT(!game_pc_level(pc) && !game_pc_hearts(pc) && !game_pc_class(pc, &rank) && !rank && !game_pc_weapon(pc, 0) && !game_pc_art_level(pc, 5));
    WANT(!game_pc_art(pc, 0) && !game_pc_palette(pc, 0) && !game_pc_own_name(pc, name, sizeof name));
}

int main(void) {
    int rows[GAME_PCS], rank, hair, color;
    char name[64], small[4];
    object_at = (uint64_t)(uintptr_t)save;
    memcpy(who(0), "Rook", 5), memcpy(who(11), "Elf", 4), memset(who(12), 'x', 64), memcpy(who(13), "a\x01", 3);
    w16(who(0) + 0x50, 21), w16(who(0) + 0x62, 300), w16(who(0) + 0x7A, 60);
    who(11)[0x7F4] = 0xFB, who(14)[0x7F4] = 4, who(22)[0x7F4] = 0xFF;   // 11 has every bit but the one that says joined
    w16(who(0) + 0x7B0, 9000);                                            // never asked for the player's own
    w16(who(14) + 0x7B0, 2999), w16(who(22) + 0x7B0, 65535);
    w16(who(0) + 0x80, 0xE000 | 0x1234), w16(who(0) + 0xB4, 77);          // the row is 13 bits
    w16(who(14) + 0x80, 5), who(14)[0x2F0] = 4, w16(who(14) + 0x2F4, 10); // a weapon the tables don't have: the class's own
    who(22)[0x2F0] = 5;
    who(0)[0x5B0 + 5] = 1, who(0)[0x5B0 + 9] = 5, who(0)[0x5B0 + 255] = 2;
    w16(who(0) + 0x2F8, 0x0509), w16(who(0) + 0x2F8 + 2, 0xFFFF), w16(who(0) + 0x2F8 + 14, 0x02FF);
    w16(save + 0x1B5DC, 0x0001), w16(save + 0x1B5DC + 16, 0x0E02), w16(save + 0x1B5DC + 24, 0x1602);   // the player, an empty place, 14, 22

    WANT(game_party_now(rows) == 3 && rows[0] == 0 && rows[1] == 14 && rows[2] == 22);
    WANT(game_party_roster(rows) == 3 && rows[0] == 0 && rows[1] == 14 && rows[2] == 22);
    WANT(game_pc_level(0) == 60 && !game_pc_level(1));
    WANT(!game_pc_hearts(0) && game_pc_hearts(14) == 2 && game_pc_hearts(22) == 5);
    WANT(game_pc_class(14, &rank) == 4 && rank == 10 && game_pc_class(14, NULL) == 4);
    WANT(game_pc_weapon(0, 0) == 3 && game_pc_weapon(0, 1) == 9 && !game_pc_weapon(0, 2) && !game_pc_weapon(0, -1));
    WANT(game_pc_weapon(14, 0) == 2 && game_pc_weapon(14, 1) == 8 && !game_pc_weapon(22, 0));
    WANT(game_pc_art_level(0, 9) == 5 && !game_pc_art_level(0, 0) && !game_pc_art_level(0, 256) && !game_pc_art_level(0, -1));
    WANT(game_pc_art(0, 0) == 5 && game_pc_art(0, 1) == 9 && game_pc_art(0, 2) == 255 && !game_pc_art(0, 3) && !game_pc_art(0, -1));
    WANT(game_pc_palette(0, 0) == 9 && !game_pc_palette(0, 1) && !game_pc_palette(0, 2) && game_pc_palette(0, 7) == 255 && !game_pc_palette(0, 8) && !game_pc_palette(0, -1));
    WANT(game_pc_own_name(0, name, sizeof name) == 4 && !strcmp(name, "Rook"));
    WANT(!game_pc_own_name(0, small, sizeof small));                                                   // no room: none, not half of it
    WANT(!game_pc_own_name(12, name, sizeof name) && !game_pc_own_name(13, name, sizeof name) && !game_pc_own_name(1, name, sizeof name));   // no end, no text, empty
    WANT(game_avatar_looks(&hair, &color) == 1 && hair == 21 && color == 300);
    w16(save + 0x1B5DC + 8, 0x0203), w16(save + 0x1B5DC + 16, 0x0003), w16(save + 0x1B5DC + 24, 0xFF02);   // hired avatars, a row there is none of
    WANT(game_party_now(rows) == 1 && rows[0] == 0);
    nothing(-1), nothing(GAME_PCS), nothing(0x7fffffff);
    for (int i = 0; i < 8; i++) w16(save + 0x1B5DC + 8 * i, 0x0B02 + 0x100 * i);   // four places, though what follows looks like more
    WANT(game_party_now(rows) == 4 && rows[3] == 14);

    world = 0;   // the title screen, or a save that is loading
    nothing(0), nothing(14);
    WANT(!game_party_now(rows) && !game_party_roster(rows) && !game_avatar_looks(&hair, &color) && !hair && !color);
    world = 1, object_at = 0;
    nothing(0);
    WANT(!game_party_now(rows) && !game_party_roster(rows) && !wrong);
    puts(fails ? "FAILED" : "ok");
    return fails != 0;
}
