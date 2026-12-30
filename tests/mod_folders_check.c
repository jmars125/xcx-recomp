// The C side of tests/mod_folders_test.py: mod_switch.c with the runtime it asks made up here.
#include <stdio.h>
#include <string.h>
#include "../runtime/mod_switch.c"
#include "../runtime/mod_carry_rows.c"

static const char *env_value;
static int feature_on, asked;
static uint32_t version;
int cfg_from_env(const char *name) { return !strcmp(name, "XCX_EXAMPLE") && env_value; }
const char *cfg_get(const char *name) { return cfg_from_env(name) ? env_value : NULL; }
int mod_state_feature(const char *feature, char *owner, size_t cap) {
    (void)owner, (void)cap;
    asked++;
    return !strcmp(feature, "example") && feature_on;
}
uint32_t mod_state_features_version(void) { return version; }
uint32_t mod_data_pages_version(void) { return 7; }
int mod_data_page_value(const char *folder, const char *field, int *type, int *value, char *option, size_t cap) {
    if (strcmp(folder, "example")) return 0;
    if (!strcmp(field, "arcs")) return *type = MOD_ENUM, *value = 1, snprintf(option, cap, "enemies"), 1;
    if (!strcmp(field, "lines")) return *type = MOD_INTEGER, *value = 12, 1;
    return 0;
}

static int wrong;
#define WANT(x) do { if (!(x)) printf("line %d: %s\n", __LINE__, #x), wrong++; } while (0)

int main(void) {
    ModSwitch s = {.feature = "example", .env = "XCX_EXAMPLE", .on_words = "on_you|enemies|all"};
    WANT(!mod_switch_on(&s) && asked == 1);
    for (int i = 0; i < 100; i++) mod_switch_on(&s);
    WANT(asked == 1);   // nothing changed: nothing asked
    feature_on = 1, version++;
    WANT(mod_switch_on(&s) && mod_switch_on(&s) && asked == 2);
    feature_on = 0, version++;
    WANT(!mod_switch_on(&s));
    static const struct { const char *v; int on; } words[] = {
        {"all", 1}, {"on_you", 1}, {"enemies", 1}, {"off", 0}, {"", 0}, {"al", 0}, {"alls", 0}, {"on_you|enemies", 0}};
    for (size_t i = 0; i < sizeof words / sizeof *words; i++) {
        env_value = words[i].v, version++;
        WANT(mod_switch_on(&s) == words[i].on);
    }

    env_value = NULL;
    char out[32];
#define CHOICE(field, options) mod_switch_choice(&s, field, "XCX_EXAMPLE", options, "all", out, sizeof out)
    WANT(CHOICE("arcs", "on_you|enemies|all") && !strcmp(out, "enemies"));    // the settings page's
    WANT(!CHOICE("arcs", "on_you|all") && !strcmp(out, "all"));               // an option this code doesn't know: the default
    WANT(CHOICE("lines", NULL) && !strcmp(out, "12"));
    WANT(!CHOICE("gone", NULL) && !strcmp(out, "all"));                       // a field the folder doesn't have
    env_value = "on_you";
    WANT(CHOICE("arcs", "on_you|enemies|all") && !strcmp(out, "on_you"));     // the environment wins
    env_value = "nonsense";
    WANT(CHOICE("arcs", "on_you|enemies|all") && !strcmp(out, "enemies"));    // unless it is nothing known
    WANT(mod_switch_choices_version() == 7);
    if (!wrong) puts("ok");
    return wrong != 0;
}
