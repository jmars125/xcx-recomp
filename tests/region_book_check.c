// runtime/region_book.h on a model of the Enemy Index filter's record list (a header, the five continents' checkboxes
// 0x74..0x78, Other 0x79, the next section, the end record): a checkbox per mod region goes in before Other, in the
// order given, as a copy of Other's record with its own code and label; everything else stays byte for byte; and the
// game's list stays in use (0 returned) with nothing to add, without the Cauldros-then-Other pair, or without room.
// Built and run by tests/region_book_test.py.
#include <stdio.h>
#include <string.h>

#include "region_book.h"

static int failures, checks;
#define CHECK(cond, ...)                                                                                              \
    do {                                                                                                              \
        checks++;                                                                                                     \
        if (!(cond)) {                                                                                                \
            failures++;                                                                                               \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);                                                               \
            printf(__VA_ARGS__);                                                                                      \
            printf("\n");                                                                                             \
        }                                                                                                             \
    } while (0)

// A record: code, kind, flags, label, and mask bytes that differ per record (so a wrong copy shows).
static size_t rec(uint8_t *at, uint16_t code, uint8_t kind, uint16_t label) {
    memset(at, 0, BOOK_REC);
    at[0] = (uint8_t)code, at[1] = (uint8_t)(code >> 8), at[2] = kind, at[3] = 0;
    at[4] = (uint8_t)label, at[5] = (uint8_t)(label >> 8);
    for (int i = 6; i < (int)BOOK_REC; i++) at[i] = (uint8_t)(code * 7 + i);
    return BOOK_REC;
}

// The model list; *other is set to Other's record offset.
static size_t model(uint8_t *list, size_t *other) {
    size_t n = 0;
    n += rec(list + n, 0, 1, 0x1f);   // Region Found header
    for (uint16_t code = 0x74; code <= 0x78; code++) n += rec(list + n, code, 2, (uint16_t)(0x20b + code - 0x74));
    *other = n;
    n += rec(list + n, 0x79, 2, 0x210);   // Other
    n += rec(list + n, 0, 1, 0x20);       // Weather header
    n += rec(list + n, 0x7a, 2, 0x211);
    n += rec(list + n, 0, 4, 0);          // end
    return n;
}

int main(void) {
    uint8_t list[64 * BOOK_REC], out[64 * BOOK_REC];
    size_t other, size = model(list, &other);
    CHECK(book_size(list) == size, "size %zu, expected %zu", book_size(list), size);

    // Two mod regions: 24 and 255.
    const uint8_t ids[] = {24, 255};
    memset(out, 0xcc, sizeof out);
    size_t got = book_grow(list, ids, 2, out, sizeof out);
    CHECK(got == size + 2 * BOOK_REC, "grown size %zu", got);
    CHECK(!memcmp(out, list, other), "records before Other changed");
    for (int i = 0; i < 2; i++) {
        const uint8_t *r = out + other + i * BOOK_REC;
        CHECK(book_u16(r) == BOOK_CODE_BASE + ids[i], "box %d code %#x", i, book_u16(r));
        CHECK(book_u16(r + 4) == BOOK_LABEL_BASE + ids[i], "box %d label %#x", i, book_u16(r + 4));
        CHECK(r[2] == 2 && r[3] == list[other + 3], "box %d kind/flags", i);
        CHECK(!memcmp(r + 6, list + other + 6, BOOK_REC - 6), "box %d masks differ from Other's", i);
        CHECK(book_code_region(book_u16(r)) == ids[i], "box %d code -> region", i);
        CHECK(book_label_region(book_u16(r + 4)) == ids[i], "box %d label -> region", i);
    }
    CHECK(!memcmp(out + other + 2 * BOOK_REC, list + other, size - other), "Other and after changed");
    CHECK(book_size(out) == got, "grown list's end record");
    CHECK(out[got] == 0xcc, "wrote past the grown list");

    // Nothing to add, too little room, exact room.
    CHECK(book_grow(list, ids, 0, out, sizeof out) == 0, "no regions");
    CHECK(book_grow(list, ids, 2, out, size + BOOK_REC) == 0, "room for one box only");
    CHECK(book_grow(list, ids, 2, out, size + 2 * BOOK_REC) == size + 2 * BOOK_REC, "exact room");

    // No Cauldros-then-Other pair of checkboxes: the game's list stays.
    uint8_t moved[64 * BOOK_REC];
    memcpy(moved, list, size);
    rec(moved + other - BOOK_REC, 0x77, 2, 0x20e);   // the record before Other is not Cauldros
    CHECK(book_grow(moved, ids, 2, out, sizeof out) == 0, "no Cauldros before Other");
    memcpy(moved, list, size);
    moved[other + 2] = 1;   // Other is a header, not a checkbox
    CHECK(book_grow(moved, ids, 2, out, sizeof out) == 0, "Other not a checkbox");

    // A list with no end record within BOOK_SCAN records: none.
    static uint8_t endless[(BOOK_SCAN + 1) * BOOK_REC];
    for (unsigned i = 0; i <= BOOK_SCAN; i++) rec(endless + i * BOOK_REC, 0x74, 2, 0);
    CHECK(book_size(endless) == 0, "no end record");
    CHECK(book_grow(endless, ids, 2, out, sizeof out) == 0, "no end record: the game's list stays");

    // Which zones get a box, and which codes and labels are ours.
    CHECK(!book_zone_ok(0) && !book_zone_ok(2) && !book_zone_ok(4) && !book_zone_ok(5) && !book_zone_ok(6) &&
              !book_zone_ok(7) && !book_zone_ok(20) && !book_zone_ok(256),
          "continents, 20 and out of range refused");
    CHECK(book_zone_ok(1) && book_zone_ok(23) && book_zone_ok(24) && book_zone_ok(255), "other zones taken");
    CHECK(book_code_region(0x79) == -1 && book_code_region(0x8e) == -1 && book_code_region(0x8000) == -1 &&
              book_code_region(0xffff) == -1 && book_code_region(0x200) == -1,
          "game codes are not ours");
    CHECK(book_label_region(0x210) == -1 && book_label_region(0xf100) == -1, "game labels are not ours");

    printf("%d checks, %d failed\n", checks, failures);
    return failures != 0;
}
