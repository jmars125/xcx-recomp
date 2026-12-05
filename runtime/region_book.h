// The Enemy Index filter's "Region Found" checkboxes for mod regions: the record list the filter screen is built from,
// grown by a checkbox per mod region (runtime/regions.c "Enemy Index filter" has the game side). Header-only so
// tests/region_book_check.c can test it without the game.
//
// The game builds each filter screen from a list of 18-byte records in its read-only data: u16 filter code, u8 kind
// (low four bits: 1 a section header, 2 a checkbox, 3 a break; the whole byte 4 ends the list), u8 display flags, u16
// label (a row of the filter screen's message table), then mask bytes (which of the screen's modes show the record).
// The Enemy Index's "Region Found" section is a header and six checkboxes with codes 0x74..0x79: the five continents
// and Other (0x79, "any other zone"). A mod region gets a checkbox of its own, a copy of Other's record with code
// BOOK_CODE_BASE + its id and label BOOK_LABEL_BASE + its id, inserted before Other in region id order.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define BOOK_REC 18u                  // one record
#define BOOK_SCAN 1024u               // records read at most before the end record (the game's lists are ~60)
#define BOOK_END 4u                   // the kind byte of the end record
#define BOOK_CHECKBOX 2u
#define BOOK_LAST_CONTINENT 0x78u     // Cauldros's code, the record before Other
#define BOOK_OTHER 0x79u              // Other's code
#define BOOK_CODE_BASE 0x100u         // a mod region's code: past the game's 0..0x8e, below the 0x8000 section marks
#define BOOK_LABEL_BASE 0xf000u       // a mod region's label id: far past the message table's rows

static inline uint16_t book_u16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

// The filter code of a mod region's checkbox -> its region id, or -1 for any other code.
static inline int book_code_region(uint64_t code) {
    return code >= BOOK_CODE_BASE && code < BOOK_CODE_BASE + 256 ? (int)(code - BOOK_CODE_BASE) : -1;
}

// A label id of ours -> its region id, or -1.
static inline int book_label_region(uint64_t label) {
    return label >= BOOK_LABEL_BASE && label < BOOK_LABEL_BASE + 256 ? (int)(label - BOOK_LABEL_BASE) : -1;
}

// A zone a BTL_EnBookZone row can give a checkbox of its own: not 0 (most likely "no zone"), not one of the five
// continents (2, 4, 5, 6, 7), which have theirs, not 20, the game's own "Other" group (story enemies share it), and an
// id a region can have. runtime/regions.c book_setup also asks that it be a mod region (one with hexagons).
static inline int book_zone_ok(uint32_t zone) {
    return zone > 0 && zone < 256 && zone != 2 && zone != 4 && zone != 5 && zone != 6 && zone != 7 && zone != 20;
}

// The records of list up to and with its end record; 0 when no end record comes within BOOK_SCAN records.
static inline size_t book_size(const uint8_t *list) {
    for (size_t i = 0; i < BOOK_SCAN; i++)
        if (list[i * BOOK_REC + 2] == BOOK_END) return (i + 1) * BOOK_REC;
    return 0;
}

// Writes the game's list with a checkbox per region (ids in regions[0..n), sorted, distinct) before Other into out
// (room bytes) and returns its size; returns 0, and the game's list stays in use, when there is nothing to add, the
// list has no Cauldros-then-Other pair of checkboxes, or out is too small.
static inline size_t book_grow(const uint8_t *list, const uint8_t *regions, int n, uint8_t *out, size_t room) {
    size_t size = book_size(list), other = 0;
    if (n <= 0 || !size) return 0;
    for (size_t at = BOOK_REC; at < size; at += BOOK_REC) {
        const uint8_t *r = list + at, *prev = r - BOOK_REC;
        if (book_u16(r) == BOOK_OTHER && (r[2] & 0xf) == BOOK_CHECKBOX && book_u16(prev) == BOOK_LAST_CONTINENT &&
            (prev[2] & 0xf) == BOOK_CHECKBOX) {
            other = at;
            break;
        }
    }
    if (!other || size + (size_t)n * BOOK_REC > room) return 0;
    memcpy(out, list, other);
    uint8_t *w = out + other;
    for (int i = 0; i < n; i++, w += BOOK_REC) {
        memcpy(w, list + other, BOOK_REC);
        uint16_t code = (uint16_t)(BOOK_CODE_BASE + regions[i]), label = (uint16_t)(BOOK_LABEL_BASE + regions[i]);
        w[0] = (uint8_t)code, w[1] = (uint8_t)(code >> 8);
        w[4] = (uint8_t)label, w[5] = (uint8_t)(label >> 8);
    }
    memcpy(w, list + other, size - other);
    return size + (size_t)n * BOOK_REC;
}
