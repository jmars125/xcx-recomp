// The co-op invite (runtime/coop_invite.c, docs/sim-online/invite.md). tests/coop_invite_test.py builds and runs it.
#include <stdio.h>
#include <string.h>

#include "coop_invite.h"

static int checks, failures;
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

static const char letters[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
static uint32_t state = 0x9e3779b9u;
static uint32_t rnd(void) {
    state ^= state << 13, state ^= state >> 17, state ^= state << 5;
    return state;
}

// With `count` addresses, or with 0 for a room at a relay.
static CoopInvite random_invite(unsigned count) {
    CoopInvite in = {.count = count ? count : 1};
    uint8_t r[5], id[10];
    for (int i = 0; i < 10; i++) id[i] = (uint8_t)rnd();
    if (!count) coop_invite_room(id, in.room), count = 1;
    for (int i = 0; i < 5; i++) r[i] = (uint8_t)rnd();
    coop_invite_secret(r, in.secret);
    for (unsigned i = 0; i < count; i++)
        in.address[i] = (uint64_t)(1 + rnd() % 223) << 40 | (uint64_t)(rnd() & 0xffffff) << 16 | (1 + rnd() % 65535);
    return in;
}

static int same(const CoopInvite *a, const CoopInvite *b) { return !memcmp(a, b, sizeof *a); }

static void test_there_and_back(void) {
    static const size_t lengths[] = {37 + 7, 21 + 4, 31 + 6, 40 + 7};
    for (int round = 0; round < 3000; round++) {
        unsigned count = (unsigned)round % (COOP_INVITE_ADDRESSES + 1);
        CoopInvite in = random_invite(count), out;
        char text[COOP_INVITE_MAX + 1], typed[2 * COOP_INVITE_MAX + 1];
        CHECK(coop_invite_put(&in, text) && strlen(text) == lengths[count], "%u addresses: %s", count, text);
        CHECK(coop_invite_get(text, &out) && same(&in, &out), "%s read back", text);
        CHECK(text[0] == "RDEF"[count], "an invite begins with a letter: %s", text);
        // As a player may type it: lower case, the look-alikes, spaces for hyphens or neither.
        char *t = typed;
        for (const char *p = text; *p; p++) {
            char c = *p;
            if (c == '-') {
                if (round & 1) *t++ = ' ';
                continue;
            }
            if (c == '0' && rnd() % 2) c = 'o';
            if (c == '1' && rnd() % 2) c = rnd() % 2 ? 'I' : 'l';
            if (c >= 'A' && c <= 'Z' && rnd() % 2) c = (char)(c - 'A' + 'a');
            *t++ = c;
        }
        *t = 0;
        CHECK(coop_invite_get(typed, &out) && same(&in, &out), "%s as %s", text, typed);
    }
}

static void test_mistakes(void) {
    CoopInvite out, none = {0};
    for (unsigned round = 0; round < 80; round++) {
        CoopInvite in = random_invite(round % (COOP_INVITE_ADDRESSES + 1));
        char text[COOP_INVITE_MAX + 1], bad[COOP_INVITE_MAX + 2];
        coop_invite_put(&in, text);
        size_t n = strlen(text);
        for (size_t i = 0; i < n; i++) {
            strcpy(bad, text);
            if (text[i] != '-') {
                for (int k = 0; k < 32; k++) {              // every other character in that place
                    bad[i] = letters[k];
                    CHECK(bad[i] == text[i] || (!coop_invite_get(bad, &out) && same(&out, &none)), "%s as %s", text,
                          bad);
                }
                strcpy(bad, text);
                memmove(bad + i, bad + i + 1, n - i);       // left out
                CHECK(!coop_invite_get(bad, &out), "%s as %s", text, bad);
                strcpy(bad, text);
                memmove(bad + i + 1, bad + i, n - i + 1);   // typed twice
                CHECK(!coop_invite_get(bad, &out), "%s as %s", text, bad);
            }
            for (size_t k = i + 1; k < n && k < i + 30; k++) {      // two swapped
                strcpy(bad, text);
                bad[i] = text[k], bad[k] = text[i];
                if (text[i] == '-' || text[k] == '-' || text[i] == text[k]) continue;
                CHECK(!coop_invite_get(bad, &out), "%s as %s", text, bad);
            }
        }
    }
    static const char *const no[] = {"", "-", "24872", "80", "D", "hello", "DDDDD-DDDDD-DDDDD-DDDDD-D", "R",
                                     "D0000-00000-00000-00000-0", "D1234-5678U-00000-00000-0", "D\xc3\xa4"};
    for (unsigned i = 0; i < sizeof no / sizeof *no; i++) CHECK(!coop_invite_get(no[i], &out), "\"%s\" is none", no[i]);
    CHECK(!coop_invite_get(NULL, &out), "nor is nothing");
    // Any text: never an invite whose address is none.
    int taken = 0;
    for (int round = 0; round < 2000000; round++) {
        char text[COOP_INVITE_MAX + 8];
        size_t n = round % 4 == 1 ? 21 : round % 4 == 3 ? 37 : rnd() % sizeof text;
        for (size_t i = 0; i < n; i++) text[i] = letters[rnd() % 32];
        if (n) text[0] = "DEFR"[n == 37 ? 3 : rnd() % 4];
        text[n] = 0;
        if (!coop_invite_get(text, &out)) continue;
        taken++;
        char again[COOP_INVITE_MAX + 1];
        CHECK(coop_invite_put(&out, again), "what is read can be written");
    }
    CHECK(taken < 1000, "random text passes the check one time in 1,024 at most (%d)", taken);
}

static void test_put_refuses(void) {
    char text[COOP_INVITE_MAX + 1];
    CoopInvite good = random_invite(1), in = good;
    in.count = 0;
    CHECK(!coop_invite_put(&in, text) && !text[0], "no address");
    in.count = 4;
    CHECK(!coop_invite_put(&in, text), "four");
    static const uint64_t bad[] = {0, 0x7f000001ull << 16, 0xe0000001ull << 16 | 80, 0xffffffffull << 16 | 80,
                                   0x00010203ull << 16 | 80, 1ull << 48 | 0x7f000001ull << 16 | 80};
    for (unsigned i = 0; i < sizeof bad / sizeof *bad; i++) {
        in = good, in.address[0] = bad[i];
        CHECK(!coop_invite_put(&in, text), "address %llx", (unsigned long long)bad[i]);
    }
    in = good, in.secret[7] = 0;
    CHECK(!coop_invite_put(&in, text), "a short secret");
    in = good, in.secret[0] = 'U';
    CHECK(!coop_invite_put(&in, text), "a character that is none");
    good = random_invite(0);
    in = good, in.room[15] = 0;
    CHECK(!coop_invite_put(&in, text), "a short room id");
    in = good, in.room[3] = '*';
    CHECK(!coop_invite_put(&in, text), "a character in it that is none");
    in = good, in.count = 2, in.address[1] = in.address[0];
    CHECK(!coop_invite_put(&in, text), "a room at two relays");
}

// The texts written out in docs/sim-online/invite.md: an invite of today is read by the game of tomorrow.
static void test_known(void) {
    static const char *const texts[] = {"D7Q2M-9XKDS-C0722-B150Y-W",
                                        "R7Q2M-9XKDS-C0722-B92G0-12345-6789A-BCDEF-AP"};
    for (unsigned i = 0; i < 2; i++) {
        CoopInvite in = {.count = 1, .address = {0xcb007109ull << 16 | (i ? 26900 : 24872)}, .secret = "7Q2M9XKD"}, out;
        char text[COOP_INVITE_MAX + 1];
        if (i) strcpy(in.room, "0123456789ABCDEF");
        CHECK(coop_invite_put(&in, text) && !strcmp(text, texts[i]), "%s, not %s", text, texts[i]);
        CHECK(coop_invite_get(texts[i], &out) && same(&in, &out), "%s read", texts[i]);
    }
}

static void test_settings(void) {
    size_t used;
    CHECK(coop_invite_address("192.168.1.5", 24872, &used) == (0xc0a80105ull << 16 | 24872) && used == 11, "no port");
    CHECK(coop_invite_address("203.0.113.9:40000,x", 1, &used) == (0xcb007109ull << 16 | 40000) && used == 17,
          "a port");
    static const char *const no[] = {"", "1.2.3", "1.2.3.", "1.2.3.256", "1.2.3.4:", "1.2.3.4:0", "1.2.3.4:65536",
                                     "0.0.0.0", "224.0.0.1", "255.255.255.255", "a.b.c.d", "1..2.3", "-1.2.3.4",
                                     "99999999999999999999.1.1.1"};
    for (unsigned i = 0; i < sizeof no / sizeof *no; i++)
        CHECK(!coop_invite_address(no[i], 80, &used), "\"%s\" is no address", no[i]);
    CHECK(!coop_invite_address("1.2.3.4", 0, &used), "and one without any port is none");
    char secret[COOP_INVITE_SECRET + 1];
    CHECK(coop_invite_secret_get("7q2m9xko", secret) && !strcmp(secret, "7Q2M9XK0"), "made canonical: %s", secret);
    CHECK(!coop_invite_secret_get("7q2m9xk", secret) && !coop_invite_secret_get("7q2m9xk00", secret) &&
              !coop_invite_secret_get("7q2m-9xk", secret) && !coop_invite_secret_get("", secret), "what is none");
    uint8_t low[5] = {0}, high[5] = {255, 255, 255, 255, 255};
    coop_invite_secret(low, secret);
    CHECK(!strcmp(secret, "00000000"), "every bit counts: %s", secret);
    coop_invite_secret(high, secret);
    CHECK(!strcmp(secret, "ZZZZZZZZ"), "every bit counts: %s", secret);
    uint8_t ten[10] = {0};
    char room[COOP_INVITE_ROOM + 1], other[COOP_INVITE_ROOM + 1];
    coop_invite_room(ten, room);
    CHECK(!strcmp(room, "0000000000000000"), "a room id: %s", room);
    for (int bit = 0; bit < 80; bit++) {
        memset(ten, 0, sizeof ten), ten[bit / 8] = (uint8_t)(1 << bit % 8);
        coop_invite_room(ten, other);
        int differ = 0;
        for (int i = 0; i < COOP_INVITE_ROOM; i++) differ += other[i] != room[i];
        CHECK(differ == 1 && strlen(other) == COOP_INVITE_ROOM, "bit %d is one character's: %s", bit, other);
    }
}

int main(void) {
    test_there_and_back();
    test_mistakes();
    test_known();
    test_put_refuses();
    test_settings();
    printf("coop_invite: %d checks, %d failures\n", checks, failures);
    return failures != 0;
}
