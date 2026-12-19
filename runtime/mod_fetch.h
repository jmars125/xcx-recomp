// HTTPS downloads for the mod library (runtime/mod_library.c).
#pragma once
#include <stddef.h>
#include <stdint.h>

// Called while a download runs: bytes so far and the total (0 when the server sends no length).
typedef void (*FetchProgress)(uint64_t done, uint64_t total, void *ctx);

// Downloads url, which must start with https://, into the new file path (redirects to other https URLs are
// followed). At most max bytes. NULL on success, else an English reason; a failed download leaves no file at path.
const char *mod_fetch(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx);

// Reasons a caller tells apart by comparing with these (strcmp); the others are only shown.
#define MOD_FETCH_TOO_BIG "the file is larger than the library says"
#define MOD_FETCH_NOT_SAVED "the download could not be saved in the mods folder"   // the file at path could not be made
#define MOD_FETCH_WRITE_FAILED "the file could not be written to the disk"
#define MOD_FETCH_STOPPED "the download was stopped"

// mod_fetch with two more parts, for the in-game update's download (runtime/update_get.c): stop (may be NULL) is read
// between reads, and a nonzero value ends the download with MOD_FETCH_STOPPED (no file left); *unreachable (may be NULL)
// is set to 1 when the server could not be reached at all (no connection, a name that does not resolve, a timeout).
const char *mod_fetch_ex(const char *url, const char *path, uint64_t max, FetchProgress progress, void *ctx,
                         const volatile int *stop, int *unreachable);
