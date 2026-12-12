// Test double for the Online routing (runtime/online_route.c) and the extra steps of the Lua driver that exercise the add-on
// behind host.online.register_addon. online_addon_register records the struct it is given; no game, no Lua of its own.
// Steps: addon=create | addon=join[:text] | addon=friends | addon=leave | areport=<status>[:failure text] | oreport=<0|1>[:failure text] | areport0=<status> | oreport0=<0|1> | oreportold=<0|1> | atoast=<text> | wait=begin | wait=end | wait=result
// ADDON_TEST_TAKEN=1 pretends another add-on registered first.
#include "host.h"
#include "mod_native_ui.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static OnlineAddon seen, foreign;
static int have, calls, accepted;
static unsigned long seen_name_len;

static const OnlineAddon *taken(void) {
    static const OnlineAddon other = {.size = sizeof(OnlineAddon), .name = "other"};
    foreign = other;
    return getenv("ADDON_TEST_TAKEN") ? &foreign : NULL;
}

int online_addon_register(const OnlineAddon *a) {
    calls++;
    if (!a || a->size < offsetof(OnlineAddon, options) + sizeof a->options) return 0;
    if (have || taken()) return 0;
    memset(&seen, 0, sizeof seen);
    memcpy(&seen, a, a->size < sizeof seen ? a->size : sizeof seen);
    seen_name_len = seen.name ? (unsigned long)strlen(seen.name) : 0;
    have = accepted = 1;
    return 1;
}

// The adapter fixture (tests/native_ui/adapter.c) sets this to a fake add-on whose handlers record their calls and return a chosen value.
const OnlineAddon *addon_test_override;

// The session flag simulated online keeps; the adapter fixture has its own, which records the calls.
__attribute__((weak)) void online_ext_session(int on) { (void)on; }
// mod_native_ui.c logs a dropped leave; the adapter fixture has its own rt_log.
__attribute__((weak)) void rt_log(const char *fmt, ...) { (void)fmt; }

// The add-on the registry handed to online_addon_register, and a way to forget it so the fixture can go on without one.
const OnlineAddon *addon_test_seen(void) { return have ? &seen : NULL; }
void addon_test_forget(void) { have = 0; }

const OnlineAddon *online_addon(void) { return addon_test_override ? addon_test_override : have ? &seen : taken(); }

int addon_step(const char *arg) {
    if (!strncmp(arg, "addon=", 6)) {
        const OnlineAddon *a = online_addon();
        if (!a) { printf("addon none\n"); return 1; }
        const char *what = arg + 6;
        if (!strcmp(what, "create")) { char code[16] = "junk"; int r = a->create(code, 4); printf("addon create %d code=[%s]\n", r, code); }
        else if (!strncmp(what, "join", 4)) { int r = a->join(what[4] == ':' ? what + 5 : ""); printf("addon join %d\n", r); }
        else if (!strcmp(what, "friends")) printf("addon friends %d\n", a->friends());
        else if (!strcmp(what, "leave")) { a->leave(); printf("addon leave\n"); }
        else if (!strcmp(what, "start")) { if (a->start) a->start(); printf("addon start %d\n", a->start != NULL); }
        else return 0;
        return 1;
    }
    if (!strncmp(arg, "areport=", 8)) {
        unsigned status = (unsigned)atoi(arg + 8);
        const char *colon = strchr(arg + 8, ':');
        int r = mod_native_ui_addon_report(online_addon_wait(), status, colon ? colon + 1 : NULL);
        printf("areport %d result=%u\n", r, mod_native_ui_result());
        return 1;
    }
    if (!strncmp(arg, "oreport=", 8)) { // host.h's online_addon_report, as a native add-on calls it
        const char *colon = strchr(arg + 8, ':');
        int r = online_addon_report(online_addon_wait(), atoi(arg + 8), colon ? colon + 1 : NULL);
        printf("oreport %d result=%u\n", r, mod_native_ui_result());
        return 1;
    }
    if (!strncmp(arg, "oreport0=", 9) || !strncmp(arg, "areport0=", 9)) { // the number 0, which is always refused
        int r = arg[0] == 'o' ? online_addon_report(0, atoi(arg + 9), NULL) : mod_native_ui_addon_report(0, (unsigned)atoi(arg + 9), NULL);
        printf("%s %d result=%u\n", arg[0] == 'o' ? "oreport0" : "areport0", r, mod_native_ui_result());
        return 1;
    }
    if (!strncmp(arg, "oreportold=", 11)) { // the number of the wait opened before the open one
        int r = online_addon_report(online_addon_wait() - 1, atoi(arg + 11), NULL);
        printf("oreportold %d result=%u\n", r, mod_native_ui_result());
        return 1;
    }
    if (!strncmp(arg, "wait=", 5)) { // the card hooks' answer wait: begin opens a new one with a number, end closes it
        if (!strcmp(arg + 5, "begin")) printf("wait begin %u\n", mod_native_ui_begin());
        else if (!strcmp(arg + 5, "end")) printf("wait end %u\n", mod_native_ui_end());
        else if (!strcmp(arg + 5, "result")) printf("wait result %u\n", mod_native_ui_result());
        else return 0;
        return 1;
    }
    if (!strncmp(arg, "atoast=", 7)) {
        printf("atoast %d\n", online_addon_toast(arg + 7));
        return 1;
    }
    return 0;
}

void addon_summary(void) {
    if (!have) { printf("addon registered=0 calls=%d\n", calls); return; }
    printf("addon registered=1 calls=%d name=%s name_len=%lu options=%u size=%u create=%d join=%d friends=%d leave=%d flags=%u start=%d\n", calls, seen.name,
           seen_name_len, seen.options, seen.size, seen.create != NULL, seen.join != NULL, seen.friends != NULL, seen.leave != NULL, seen.flags, seen.start != NULL);
}
