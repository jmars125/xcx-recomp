// runtime/file_cancel.c on stand-in holders and jobs: which jobs a holder keeps, and so may cancel, and which it forgets.
// Built and run by tests/file_cancel_test.py.
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "../runtime/file_cancel.c"

static int failures, logged;
void rt_log(const char *fmt, ...) { (void)fmt; logged++; }

#define CHECK(cond, what) do { if (!(cond)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, what); } } while (0)

static _Alignas(8) unsigned char holder[0xb0], job[0x210], other[0xb0];
#define AT(p) ((uint64_t)(uintptr_t)(p))

static uint64_t after(uint64_t held, int in_use, uint64_t listener) {
    ST64(AT(holder) + HOLDER_JOB, held);
    ST64(AT(job) + JOB_LISTENER, listener);
    job[JOB_IN_USE] = (unsigned char)in_use;
    rt_file_cancel_check(AT(holder));
    return LD64(AT(holder) + HOLDER_JOB);
}

int main(void) {
    strcpy((char *)holder + HOLDER_NAME, "/map/missing.wimtp");
    strcpy((char *)job + JOB_NAME, "ui/image/page.wilay");
    CHECK(after(0, 1, AT(other)) == 0, "a holder without a read stays without one");
    CHECK(after(AT(job), 1, AT(holder)) == AT(job), "its own read stays its own, to be canceled");
    CHECK(after(AT(job), 0, AT(holder)) == 0, "a free job is forgotten, although it still names the holder");
    CHECK(after(AT(job), 0, AT(other)) == 0, "a free job of another reader too");
    CHECK(logged == 0, "nothing to say about any of them");
    CHECK(after(AT(job), 1, AT(other)) == 0, "another reader's job is forgotten");
    CHECK(logged == 1, "and said");
    CHECK(after(AT(job), 1, 0) == 0, "a job without a listener (being set up, or canceled) is forgotten");
    CHECK(LD64(AT(job) + JOB_LISTENER) == 0 && job[JOB_IN_USE] == 1 && !strcmp((char *)job + JOB_NAME, "ui/image/page.wilay"),
          "the job itself is never written");
    for (int i = 0; i < 100; i++) after(AT(job), 1, AT(other));
    CHECK(logged == 8, "said 8 times at most");
    printf("file cancel: %s\n", failures ? "FAILED" : "ok");
    return failures != 0;
}
