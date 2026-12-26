// What a mod says about itself in its mod.json (docs/mod-catalog-cards.md): one CatRow per mod, with what its card shows
// (the "card" block), where its state lives, what it needs and what it conflicts with, and the health that follows from
// that. mod_catalog_card.h reads a mod.json into a row, mod_catalog_deps.h works out the health.
//
// Rows are plain copies. Strings are UTF-8, a card's own already in the menu language, and never NULL ("" when absent).
#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CAT_MODS_MAX 512       // rows in one set
#define CAT_ID 65              // a mod's id: 64 bytes + NUL
#define CAT_NAME 97
#define CAT_AUTHOR 65
#define CAT_VERSION 32
#define CAT_WHY 400            // why a mod can't run, whole: the longest say what to do about it
#define CAT_LINE 161           // a tagline, a point, a caption
#define CAT_POINTS 6           // "What it does" bullets
#define CAT_TAGS 8
#define CAT_TAG 33
#define CAT_SHOTS 8            // gallery pictures (card "gallery", also read as "shots")
#define CAT_PATH 129           // a picture: a path inside the mod's folder ("card/cover.png"), "" = drawn pattern
#define CAT_LINK 257
#define CAT_NEEDS 16           // depends / conflicts listed on a row; as many as a mod.ini's requires= may name

// Where its state lives (mod.json "scope"): all saves (the default) or this save only.
enum { CAT_SCOPE_ALL = 0, CAT_SCOPE_SAVE = 1 };

// Co-op (mod.json "coop"): both players must match, or it never blocks a session. UNKNOWN (no "coop" key: the default
// for a mod.json) is to be treated exactly as BOTH; only what the player is told differs.
enum { CAT_COOP_BOTH = 0, CAT_COOP_LOCAL = 1, CAT_COOP_UNKNOWN = 2 };

// When a change takes effect (mod.json "applies"): at once, at the next area change, at the next load of a save, or
// at the next start of the game.
enum { CAT_APPLIES_LIVE = 0, CAT_APPLIES_AREA = 1, CAT_APPLIES_LOAD = 2, CAT_APPLIES_RESTART = 3 };

// Fine, a note (health_why says what), or blocked (it can't run as it stands).
enum { CAT_HEALTH_OK = 0, CAT_HEALTH_NOTE = 1, CAT_HEALTH_BLOCKED = 2 };

// The fixed categories (mod.json card "category", lower case ids; mod_catalog_category.c).
typedef enum {
    CAT_CATEGORY_OTHER = 0,    // missing or unknown id
    CAT_CATEGORY_BATTLE, CAT_CATEGORY_EXPLORATION,
    CAT_CATEGORY_STORY,        // missions and story (id "story")
    CAT_CATEGORY_CHARACTERS,   // models, outfits
    CAT_CATEGORY_GEAR,         // gear and Skells
    CAT_CATEGORY_VISUALS, CAT_CATEGORY_AUDIO, CAT_CATEGORY_INTERFACE, CAT_CATEGORY_QOL,
    CAT_CATEGORY_CHEATS,
    CAT_CATEGORY_ONLINE, CAT_CATEGORY_CLASSIC,
    CAT_CATEGORY_COUNT
} CatCategory;
// "battle", ... "quality-of-life", "other"; and back (CAT_CATEGORY_OTHER for an unknown id). "progress" is also read as
// story and "content" as exploration.
const char *cat_category_id(CatCategory c);
CatCategory cat_category_of(const char *id);

// The drawn pattern of a card with no cover picture.
enum {
    CAT_MOTIF_GRID = 0, CAT_MOTIF_MEDAL, CAT_MOTIF_CHAIN, CAT_MOTIF_RINGS, CAT_MOTIF_NET, CAT_MOTIF_BARS,
    CAT_MOTIF_GRASS, CAT_MOTIF_PEAKS, CAT_MOTIF_EYE, CAT_MOTIF_RAIN, CAT_MOTIF_COUNT
};

// Row flags.
enum {
    CAT_F_LIBRARY = 1u << 1,      // shared code other mods build on (card "library": true)
};

// One mod.json "depends" or "conflicts" entry (mod.ini requires= reads as depends with any version). Not mod.json
// "requires": that one lists capabilities (mod_state.c).
enum { CAT_DEP_MET = 0, CAT_DEP_OFF = 1, CAT_DEP_MISSING = 2, CAT_DEP_WRONG_VERSION = 3, CAT_DEP_CONFLICT_ON = 4 };
typedef struct {
    char id[CAT_ID];
    char range[CAT_VERSION];      // as written: ">=1.2", "1.x", "" = any
    int range_bad;                // it has a "version" that couldn't be kept (range is ""): counts as an unreadable range
    char name[CAT_NAME];          // the other mod's name when it is installed, else its id
    int state;                    // CAT_DEP_*, from cat_deps_apply
} CatDep;

typedef struct {
    char id[CAT_ID], name[CAT_NAME], author[CAT_AUTHOR], version[CAT_VERSION];
    char tagline[CAT_LINE];
    char points[CAT_POINTS][CAT_LINE];
    int point_count;
    CatCategory category;         // the primary one: the first the card lists
    unsigned cats;                // a bit per CatCategory the card lists (the primary included); 0 only for a row never given one
    char tags[CAT_TAGS][CAT_TAG];
    int tag_count;
    char cover[CAT_PATH], icon[CAT_PATH];   // inside the mod's folder; "" = the drawn pattern (hue, motif)
    char shots[CAT_SHOTS][CAT_PATH];
    int shot_count;
    char link_docs[CAT_LINK], link_source[CAT_LINK], link_support[CAT_LINK];
    int hue;                      // 0-359: the drawn pattern's color, from the id when the card gives none
    int motif;                    // the drawn pattern's shape, from the id
    unsigned flags;               // CAT_F_*
    int scope, coop, applies;     // CAT_SCOPE_*, CAT_COOP_*, CAT_APPLIES_*
    int on;                       // turned on, as the player set it
    int health;                   // CAT_HEALTH_*
    char health_why[CAT_WHY];     // the reason for a note or a block, "" when fine
    CatDep needs[CAT_NEEDS];      // depends
    int need_count;
    CatDep conflicts[CAT_NEEDS];
    int conflict_count;
    // Kept by cat_deps_apply (mod_catalog_deps.h): the health the row came with, before its dependencies. A new row
    // leaves dep_applied 0.
    int dep_applied, own_health;
    char own_why[CAT_WHY];
    // The name before the card's translated one, "" when there is none: search finds the mod by either.
    char name_en[CAT_NAME];
    // Each gallery picture's caption in the menu language (English when it has no translation, "" when none), and a
    // video link (card "video", https).
    char shot_caption[CAT_SHOTS][CAT_LINE];
    char link_video[CAT_LINK];
} CatRow;

#ifdef __cplusplus
}
#endif
