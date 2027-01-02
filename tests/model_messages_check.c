// A character's model part and its message queue (runtime/model_messages.c). post() does what the game's function does
// (main+0x248b30), the hook first, as in the lifted code; update() hands the messages out in order, as main+0x249250.
#include "../runtime/model_messages.c"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

#define PART_SIZE 0x2180
#define BEHIND 0x2000
#define WAITING_AT 0x2168
static int fails, checks, logs, hook_on;
static uint8_t *part;
static uint32_t out_kind[400], out_value[400];
static int n_out;

static void check(int ok, const char *what) {
    checks++;
    if (!ok) fails++, printf("FAIL %s\n", what);
}
void rt_log(const char *fmt, ...) { (void)fmt, logs++; }

static int32_t *word(unsigned at) { return (int32_t *)(part + at); }
static uint8_t *at_entry(unsigned n) { return part + ENTRIES_AT + ENTRY_SIZE * n; }

static void start(void) {
    memset(part, 0xdc, PART_SIZE + BEHIND);
    memset(at_entry(0), 0, ENTRY_SIZE);
    part[0x20fc] = 0;       // as the game sets it: the 101st message goes over the list's head
    for (int i = 1; i <= ENTRIES; i++) part[0x20fc + i] = (uint8_t)i;
    *word(FREE_AT) = ENTRIES, *word(WAITING_AT) = 0;
    n_out = logs = 0;
}
static void post(uint32_t kind, uint32_t value) {
    uint32_t message[10];
    for (int i = 0; i < 10; i++) message[i] = 0xdcdcdcdc;
    message[0] = kind, message[1] = value;
    Cpu c = {0};
    c.x[0] = (uint64_t)(uintptr_t)part, c.x[1] = (uint64_t)(uintptr_t)message;
    if (hook_on && rt_model_message(&c)) return;
    int32_t free_now = *word(FREE_AT);
    *word(FREE_AT) = free_now - 1;
    uint8_t n = part[ENTRIES_AT + 0x115c + free_now], last = part[NEWEST_AT];
    uint8_t *e = at_entry(n);
    memcpy(e, message, MESSAGE_SIZE);
    e[0x28] = n, e[0x2a] = last, part[NEWEST_AT] = n;
    at_entry(last)[0x29] = n, ++*word(WAITING_AT);
    e[0x29] = part[ENTRIES_AT + 0x28];
}
static void update(void) {
    while (*word(WAITING_AT)) {
        uint8_t *e = at_entry(part[ENTRIES_AT + 0x29]);
        out_kind[n_out] = *(uint32_t *)e, out_value[n_out++] = *(uint32_t *)(e + 4);
        part[0x20fc + ++*word(FREE_AT)] = e[0x28];
        at_entry(e[0x2a])[0x29] = e[0x29], at_entry(e[0x29])[0x2a] = e[0x2a];
        --*word(WAITING_AT);
    }
}
static int behind_written(void) {
    for (int i = 0; i < BEHIND; i++)
        if (part[PART_SIZE + i] != 0xdc) return i + 1;
    return 0;
}

int main(void) {
    part = malloc(PART_SIZE + BEHIND);
    if (!part) return 2;
    // the game alone: up to 100 is right, the 102nd message lands behind the part
    hook_on = 0, start();
    for (uint32_t i = 0; i < 100; i++) post(10, i);
    check(!behind_written() && !*word(FREE_AT), "100 messages fit");
    for (uint32_t i = 100; i < 103; i++) post(10, i);
    check(behind_written() == 0x3570 - PART_SIZE + 1, "without the hook the game writes behind the part");

    hook_on = 1, start();
    for (uint32_t i = 0; i < 100; i++) post(10 + i % 3, i);
    check(!logs && *word(WAITING_AT) == 100, "a queue that is not full is the game's alone");
    update();
    int order = n_out == 100;
    for (int i = 0; i < n_out; i++) order &= out_value[i] == (uint32_t)i && out_kind[i] == 10 + (uint32_t)i % 3;
    check(order, "100 messages come out as they went in");

    start();
    for (uint32_t i = 0; i < 255; i++) post(10, i);
    check(!behind_written(), "a full queue does not write behind the part");
    check(!*word(FREE_AT) && *word(WAITING_AT) == 100, "the counts stay those of a full queue");
    update();
    check(n_out == 100 && out_value[98] == 98 && out_value[99] == 254, "the last of a kind is the one that counts");
    check(logs == LOGGED, "the log stops after a few lines");

    start();
    for (uint32_t i = 0; i < 100; i++) post(10, i);
    for (uint32_t i = 0; i < 20; i++) post(10, 99);
    check(!logs, "the lines for replaced messages are used up");
    post(26, 1000);
    check(logs == 1, "a dropped message still gets its line");
    update();
    check(n_out == 100 && out_kind[99] == 10 && out_value[99] == 99, "another kind is dropped, what waits is kept");
    n_out = 0;
    for (uint32_t i = 0; i < 100; i++) post(7, i);
    update();
    check(n_out == 100 && out_value[0] == 0 && out_value[99] == 99 && !behind_written(), "the queue works on afterwards");
    printf("%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
