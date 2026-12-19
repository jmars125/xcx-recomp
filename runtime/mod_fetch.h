// HTTPS downloads for the mod library (runtime/mod_library.c) and the update check (runtime/update_check.c).
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Called while a download runs: bytes so far and the total (0 when the server sends no length).
typedef void (*FetchProgress)(uint64_t done, uint64_t total, void *ctx);

// Downloads url, which must start with https://, into the new file path (redirects to other https URLs are
// followed). At most max bytes. NULL on success, else an English reason; a failed download leaves no file at path.
const char *mod_fetch(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx);

// What the server answered, for a caller that tells failures apart (the update check's status window).
typedef struct FetchAnswer {
    int status;              // the final answer's HTTP status; 0 when no server answered
    int ratelimit_left;      // X-RateLimit-Remaining (GitHub's requests left this hour), -1 when the answer has none
    bool local;              // the failure was on this computer: the file could not be made or written, no curl
} FetchAnswer;

// mod_fetch that also fills ans (may be NULL: then it is mod_fetch). Any status but 200 is an error.
const char *mod_fetch_answer(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx,
                             FetchAnswer *ans);

// Reads a dump of response headers (curl -D; with redirects, several blocks: the last one counts) into ans's
// status and ratelimit_left. What the Linux path uses; on its own here for the tests.
void fetch_parse_headers(const char *text, FetchAnswer *ans);
