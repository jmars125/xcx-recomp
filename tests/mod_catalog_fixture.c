// The list of mods' made-up rows for tests: 15 mods with settings and needs of each other. English only. A check includes this
// file after ../runtime/mod_catalog.c, whose rows it fills; fresh rows come with each cat_use_fixture().
#include "../runtime/mod_catalog.h"

#include <stdio.h>
#include <string.h>

// One setting: label, the value shown, the description, aliases.
typedef struct { const char *key, *label, *value, *desc, *aliases; } FixSetting;
typedef struct {
    const char *id, *name, *author, *version, *tagline, *points[CAT_POINTS];
    CatCategory category;
    int maker, hue, motif, scope, coop, applies, on, health;
    unsigned flags;
    const char *health_why;
    const char *needs[3][2];       // {id, range}
    int parts, added, load_rank;
    FixSetting settings[4];
} FixMod;

#define OURS CAT_MAKER_OURS
#define COMM CAT_MAKER_COMMUNITY
static const FixMod kFix[] = {
    {"tailwind", "Tailwind", "TechnoOerba", "1.4.0", "Runs and Skells go a little faster with the wind behind them.",
     {"Wind that changes with the weather", "Shown beside the minimap", "Works on foot and in a Skell", "Leave it off for one of the two"},
     CAT_CATEGORY_BATTLE, OURS, 186, CAT_MOTIF_GRID, CAT_SCOPE_SAVE, CAT_COOP_BOTH, CAT_APPLIES_LIVE, 1, CAT_HEALTH_OK,
     CAT_F_SETTINGS | CAT_F_LUA, "", {{0}}, 0, 9, 0,
     {{"enabled", "Tailwind", "On", "Turns the wind on for this save. Off: as in the original game.", ""},
      {"starter", "Starter lists", "Auto", "A light wind to start with, until the weather brings its own.", ""},
      {"camera", "Camera on tailwind change", "Stay", "Where the camera goes when the wind turns.", "camera follow"},
      {"fired", "Show wind changes", "Small", "A short line when the wind turns.", ""}}},
    {"step-counter", "Step Counter", "TechnoOerba", "1.2.0", "How far you have walked, continent by continent.",
     {"Counts every step on foot", "A total for each continent"},
     CAT_CATEGORY_STORY, OURS, 44, CAT_MOTIF_MEDAL, CAT_SCOPE_SAVE, CAT_COOP_LOCAL, CAT_APPLIES_LIVE, 1, CAT_HEALTH_OK,
     CAT_F_BUILTIN | CAT_F_SETTINGS, "", {{0}}, 0, 6, 0,
     {{"enabled", "Step Counter", "On", "Steps count even while this is off.", ""},
      {"cards", "Notices", "On", "A line at each round number.", ""},
      {"units", "Units", "Auto", "Auto follows your system's measurement setting.", "miles kilometers distance"}}},
    {"long-days", "Long Days", "TechnoOerba", "1.2.0", "The sun takes its time.",
     {"Days last twice as long", "Nights stay as they are"},
     CAT_CATEGORY_EXPLORATION, OURS, 12, CAT_MOTIF_CHAIN, CAT_SCOPE_SAVE, CAT_COOP_BOTH, CAT_APPLIES_LIVE, 1, CAT_HEALTH_OK,
     CAT_F_BUILTIN | CAT_F_SETTINGS, "", {{0}}, 0, 7, 0,
     {{"enabled", "Long Days", "On", "", ""}, {"from", "Starts at", "Dawn", "", "sunrise"}}},
    {"classic.enemy-index", "Enemy Index (Classic)", "TechnoOerba", "1.0.0", "The Wii U's enemy index, back in Intel.",
     {"Every enemy you've met, with drops and haunts", "Data and code together: all or nothing"},
     CAT_CATEGORY_CLASSIC, OURS, 96, CAT_MOTIF_RINGS, CAT_SCOPE_SAVE, CAT_COOP_BOTH, CAT_APPLIES_RESTART, 0, CAT_HEALTH_OK,
     CAT_F_BUILTIN | CAT_F_DATA | CAT_F_SETTINGS, "", {{0}}, 0, 8, 3,
     {{"enabled", "Enemy Index", "Off", "", "bestiary monsters"}}},
    {"classic.title", "Classic Title", "TechnoOerba", "0.9.0", "The title screen as it was on Wii U.",
     {"The old picture and the old music"},
     CAT_CATEGORY_CLASSIC, OURS, 210, CAT_MOTIF_RINGS, CAT_SCOPE_SAVE, CAT_COOP_BOTH, CAT_APPLIES_RESTART, 0, CAT_HEALTH_NOTE,
     CAT_F_BUILTIN | CAT_F_DATA | CAT_F_SETTINGS, "Needs game version 2.0.0.", {{0}}, 0, 10, 4,
     {{"enabled", "Classic Title", "Off", "", "logo"}}},
    {"storm-watch", "Storm Watch", "TechnoOerba", "1.0.0", "Rain, storms and fog at the hours you pick.",
     {"5 parts you can turn on one by one", "A forecast on the title screen"},
     CAT_CATEGORY_ONLINE, OURS, 262, CAT_MOTIF_NET, CAT_SCOPE_SAVE, CAT_COOP_BOTH, CAT_APPLIES_LIVE, 1, CAT_HEALTH_OK,
     CAT_F_BUILTIN | CAT_F_SETTINGS | CAT_F_LUA, "", {{0}}, 5, 3, 0,
     {{"storms", "Storms", "On", "", ""}, {"forecast", "Forecast", "On", "", "title"}}},
    {"gear-labels", "Gear Labels", "TechnoOerba", "1.0.0", "The maker's name on every piece of gear.",
     {"On every item view"},
     CAT_CATEGORY_QOL, OURS, 150, CAT_MOTIF_BARS, CAT_SCOPE_ALL, CAT_COOP_LOCAL, CAT_APPLIES_LIVE, 1, CAT_HEALTH_OK,
     CAT_F_BUILTIN | CAT_F_SETTINGS, "", {{0}}, 0, 11, 0,
     {{"enabled", "Gear Labels", "On", "", ""}, {"against", "Shown for", "Leader", "", "party"}}},
    {"far-grass", "Far grass", "TechnoOerba", "1.1.0", "Grass all the way to the horizon.",
     {"Grass drawn much further out", "Settings per distance step"},
     CAT_CATEGORY_VISUALS, OURS, 110, CAT_MOTIF_GRASS, CAT_SCOPE_ALL, CAT_COOP_LOCAL, CAT_APPLIES_LIVE, 0, CAT_HEALTH_OK,
     CAT_F_BUILTIN | CAT_F_SETTINGS, "", {{0}}, 0, 5, 0,
     {{"distance", "Far grass", "Far", "", "draw distance"}}},
    {"north-isles", "North Isles", "TechnoOerba", "0.3.0", "A few made-up islands past the edge of the map.",
     {"A whole new area to explore", "Its own collectibles"},
     CAT_CATEGORY_EXPLORATION, OURS, 200, CAT_MOTIF_PEAKS, CAT_SCOPE_SAVE, CAT_COOP_BOTH, CAT_APPLIES_RESTART, 0, CAT_HEALTH_OK,
     CAT_F_DATA | CAT_F_SETTINGS | CAT_F_REMOVABLE, "", {{0}}, 0, 4, 2,
     {{"map", "Show on the map", "On", "", ""}}},
    {"fp-camera", "First-Person Camera", "a community modder", "0.9.0", "See Mira through your avatar's eyes.",
     {"Press R3 to switch views", "Head bob and FOV settings", "Steps back to third person for cutscenes"},
     CAT_CATEGORY_VISUALS, COMM, 330, CAT_MOTIF_EYE, CAT_SCOPE_ALL, CAT_COOP_LOCAL, CAT_APPLIES_LIVE, 1, CAT_HEALTH_OK,
     CAT_F_SETTINGS | CAT_F_LUA | CAT_F_REMOVABLE, "", {{"free-camera-core", ">=1.0"}}, 0, 12, 0,
     {{"fov", "Field of view", "90", "How wide the view is in first person. Wider shows more but bends the edges.", "fov"},
      {"height", "Camera height", "Eye level", "", ""}, {"bob", "Head bob", "Light", "", ""}}},
    {"sharper-skells", "Sharper Skells", "a texture modder", "2.1.0", "Rebuilt Skell textures at 4x the detail.",
     {"Every Skell frame redone"},
     CAT_CATEGORY_VISUALS, COMM, 24, CAT_MOTIF_BARS, CAT_SCOPE_ALL, CAT_COOP_LOCAL, CAT_APPLIES_RESTART, 1, CAT_HEALTH_NOTE,
     CAT_F_DATA | CAT_F_REMOVABLE, "Overlaps 2 files with Skell Paint Pack (this one wins)", {{0}}, 0, 2, 1, {{0}}},
    {"mira-weather", "Mira Weather Pack", "a community modder", "1.0.0", "Twelve new kinds of weather across five continents.",
     {"New storms, fogs and auroras"},
     CAT_CATEGORY_EXPLORATION, COMM, 228, CAT_MOTIF_RAIN, CAT_SCOPE_ALL, CAT_COOP_BOTH, CAT_APPLIES_RESTART, 1, CAT_HEALTH_BLOCKED,
     CAT_F_DATA | CAT_F_LUA | CAT_F_SETTINGS | CAT_F_REMOVABLE, "Needs Weather Core 1.2 (not installed)",
     {{"weather-core", ">=1.2"}}, 0, 1, 5,
     {{"storms", "Storm chance", "Normal", "", "rain weather"}}},
    {"photo-plus", "Photo Mode Plus", "a community modder", "1.3.0", "Free camera, filters and poses for screenshots.",
     {"Pause anywhere and fly the camera"},
     CAT_CATEGORY_QOL, COMM, 300, CAT_MOTIF_EYE, CAT_SCOPE_ALL, CAT_COOP_LOCAL, CAT_APPLIES_LIVE, 0, CAT_HEALTH_OK,
     CAT_F_LUA | CAT_F_SETTINGS | CAT_F_REMOVABLE, "", {{"free-camera-core", ""}, {"pose-kit", ">=1.0"}}, 0, 0, 0,
     {{"speed", "Free camera speed", "Normal", "", "screenshot"}}},
    {"free-camera-core", "Free Camera Core", "a community modder", "1.1.0", "Shared camera code that other mods build on.",
     {"Does nothing by itself", "Lets camera mods share one hook instead of fighting over it"},
     CAT_CATEGORY_QOL, COMM, 170, CAT_MOTIF_RINGS, CAT_SCOPE_ALL, CAT_COOP_LOCAL, CAT_APPLIES_LIVE, 1, CAT_HEALTH_OK,
     CAT_F_LIBRARY | CAT_F_LUA | CAT_F_REMOVABLE, "", {{0}}, 0, 0, 0, {{0}}},
    {"pose-kit", "Pose Kit", "a community modder", "1.0.0", "Poses and expressions for photo mods.",
     {"40 poses, 12 expressions"},
     CAT_CATEGORY_QOL, COMM, 280, CAT_MOTIF_MEDAL, CAT_SCOPE_ALL, CAT_COOP_LOCAL, CAT_APPLIES_LIVE, 0, CAT_HEALTH_OK,
     CAT_F_LIBRARY | CAT_F_DATA | CAT_F_REMOVABLE, "", {{0}}, 0, 0, 6, {{0}}},
};
#undef OURS
#undef COMM

static int cat_fixture_count(void) { return (int)(sizeof kFix / sizeof *kFix); }

// Fills the rows and settings of the fixture (rows: cat_fixture_count(); settings: up to cap). Dependencies are
// checked against the fixture's own rows. Returns the settings written.
static int cat_fixture_fill(CatRow *rows, CatSetting *settings, int cap) {
    const int n = cat_fixture_count();
    int ns = 0;
    for (int i = 0; i < n; i++) {
        const FixMod *f = &kFix[i];
        CatRow *r = &rows[i];
        memset(r, 0, sizeof *r);
        snprintf(r->id, sizeof r->id, "%s", f->id);
        snprintf(r->name, sizeof r->name, "%s", f->name);
        snprintf(r->author, sizeof r->author, "%s", f->author);
        snprintf(r->version, sizeof r->version, "%s", f->version);
        snprintf(r->tagline, sizeof r->tagline, "%s", f->tagline);
        for (int p = 0; p < CAT_POINTS && f->points[p]; p++) snprintf(r->points[r->point_count++], CAT_LINE, "%s", f->points[p]);
        r->category = f->category;
        r->maker = f->maker, r->hue = f->hue, r->motif = f->motif;
        r->scope = f->scope, r->coop = f->coop, r->applies = f->applies;
        r->on = f->on, r->health = f->health, r->flags = f->flags;
        snprintf(r->health_why, sizeof r->health_why, "%s", f->health_why);
        r->parts = f->parts, r->added = (uint32_t)f->added, r->load_rank = f->load_rank;
        for (int s = 0; s < 4 && f->settings[s].key; s++) {
            r->setting_count++;
            if (ns >= cap) continue;
            CatSetting *c = &settings[ns++];
            memset(c, 0, sizeof *c);
            c->row = i;
            snprintf(c->key, sizeof c->key, "%s", f->settings[s].key);
            snprintf(c->label, sizeof c->label, "%s", f->settings[s].label);
            snprintf(c->value, sizeof c->value, "%s", f->settings[s].value);
            snprintf(c->desc, sizeof c->desc, "%s", f->settings[s].desc);
            snprintf(c->aliases, sizeof c->aliases, "%s", f->settings[s].aliases);
        }
    }
    for (int i = 0; i < n; i++)   // dependencies, once every row is there
        for (int d = 0; d < 3 && kFix[i].needs[d][0]; d++) {
            CatDep *dep = &rows[i].needs[rows[i].need_count++];
            snprintf(dep->id, sizeof dep->id, "%s", kFix[i].needs[d][0]);
            snprintf(dep->range, sizeof dep->range, "%s", kFix[i].needs[d][1]);
            int j = -1;
            for (int k = 0; k < n; k++) if (!strcmp(rows[k].id, dep->id)) j = k;
            snprintf(dep->name, sizeof dep->name, "%s", j >= 0 ? rows[j].name : dep->id);
            dep->state = j < 0 ? CAT_DEP_MISSING : rows[j].on ? CAT_DEP_MET : CAT_DEP_OFF;
        }
    return ns;
}

__attribute__((unused)) static void cat_use_fixture(void) {
    g_source = NULL;
    if (!rows_room()) exit(2);
    g_count = cat_fixture_count();
    g_setting_count = cat_fixture_fill(g_rows, g_settings, CAT_SETTINGS_MAX);
    g_generation++;
}
