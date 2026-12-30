// The list of mods in the log (test hook XCX_CATALOG_DUMP, runtime/cfg_rows/test_mod_catalog.inc), so a boot shows what the
// model reads from the mods folder and the library. It turns the list on (cat_source_install), and a thread of its own asks
// for the rows (cat_refresh) until the library has read its own list, which comes over the network, and a set built after that
// is there. Then it logs every row and setting, once. After 60 s it logs what it has.
#include "mod_catalog_source.h"
#include "host.h"
#include "mod_library.h"
#include "platform/platform.h"
#include "test_hooks.h"

#include <stdio.h>
#include <string.h>

static void dump(void *arg) {
    (void)arg;
    static ModLibStatus lib;
    const uint64_t before = cat_generation();
    uint64_t idle_at = 0;   // the generation when the library was first seen done. The next set may have been begun before; the one after wasn't
    int whole = 0;
    for (int i = 0; i < 600 && !whole; i++) {   // 60 s at most
        cat_refresh();
        const uint64_t gen = cat_generation();
        if (gen != before) {   // the first set: the library has begun to read
            modlib_status(&lib);
            if (!idle_at && lib.state == MODLIB_IDLE) idle_at = gen;
            whole = idle_at && gen >= idle_at + 2;
        }
        if (!whole) plat_sleep_ms(100);
    }
    if (cat_generation() == before) {
        rt_log("catalog dump: no rows within 60 s");
        return;
    }
    if (!whole) rt_log("catalog dump: the library was not done within 60 s; its mods that aren't installed may be missing");
    else if (!lib.index_ok) rt_log("catalog dump: the library's list could not be read; its mods that aren't installed are missing");
    rt_log("catalog dump: %d rows, %d settings", cat_count(), cat_setting_count());
    for (int i = 0; i < cat_count(); i++) {
        const CatRow *r = cat_row(i);
        char needs[400] = "";
        for (int d = 0; d < r->need_count; d++)
            snprintf(needs + strlen(needs), sizeof needs - strlen(needs), "%s%s%s=%d", d ? "," : "", r->needs[d].id,
                     r->needs[d].range_bad ? "?" : r->needs[d].range, r->needs[d].state);
        rt_log("catalog row: %s | %s | %s | %s | %s | cat=%s flags=0x%x on=%d applies=%d rank=%d added=%u parts=%d "
               "settings=%d health=%d %s | needs=%s | cover=%s hue=%d | source=%s",
               r->id, r->name, r->author, r->version, r->tagline, cat_category_id(r->category), r->flags, r->on,
               r->applies, r->load_rank, r->added, r->parts, r->setting_count, r->health, r->health_why, needs,
               r->cover, r->hue, cat_source_name(cat_row_source(r)));
    }
    for (int i = 0; i < cat_setting_count(); i++) {
        const CatSetting *c = cat_setting(i);
        rt_log("catalog setting: %s.%s | %s | %s | aliases=%s", cat_row(c->row)->id, c->key, c->label, c->value,
               c->aliases);
    }
}

void cat_dump_start(void) {
    if (!TEST_HOOKS_ON() || !test_key_set("XCX_CATALOG_DUMP")) return;
    cat_source_install();
    plat_thread_spawn(dump, NULL, "catalog dump", PLAT_STACK_MIN);
}
