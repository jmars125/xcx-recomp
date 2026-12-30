// The key is 32 random bytes in the user's own folder, not in the game's: what is unpacked into the game's folder can't bring one along.
//   Windows  %LOCALAPPDATA%\XCX Recomp\script-mods.key
//   Linux    $XDG_DATA_HOME/xcx-recomp/script-mods.key (~/.local/share)
// It is made with the first library. Without it, or with another one, every library is made again. It guards against libraries from elsewhere and
// nothing else: a program that runs as the user can read it, and files unpacked over the game itself, or over the Setup in its folder, are as
// much a danger as they always were.
#include "wasm_key.h"
#include "platform/platform.h"
#include "sha256.h"
#include "wasm_kit.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

enum { KEY = 32, BLOCK = 64 };
#define SIGNED ", \"signature\": \""

static int where(char dir[1100], char path[1300]) {
    char base[1000];
#ifdef _WIN32
    if (!plat_getenv("LOCALAPPDATA", base, sizeof base) || (base[1] != ':' && base[0] != '\\')) return 0;   // a whole path, never one in the game's folder
    snprintf(dir, 1100, "%s/XCX Recomp", base);
#else
    if (plat_getenv("XDG_DATA_HOME", base, sizeof base) && base[0] == '/') snprintf(dir, 1100, "%s/xcx-recomp", base);
    else if (plat_getenv("HOME", base, sizeof base) && base[0] == '/') snprintf(dir, 1100, "%s/.local/share/xcx-recomp", base);
    else return 0;
#endif
    snprintf(path, 1300, "%s/script-mods.key", dir);
    return 1;
}

static int read_key(const char *path, uint8_t key[KEY]) {
    uint64_t n = 0;
    uint8_t *p = plat_file_size(path) == KEY ? plat_file_read(path, &n) : NULL;
    const int ok = p && n == KEY;
    if (ok) memcpy(key, p, KEY);
    free(p);
    return ok;
}

int wasm_key_make(void) {
    char dir[1100], path[1300];
    uint8_t key[KEY];
    if (!where(dir, path)) return 0;
    if (read_key(path, key)) return 1;
    plat_file_mkdir_p(dir);
    PlatFile *f = plat_fs_create(path, NULL);
    if (f) plat_file_close(f);
    // Written in place under a lock, so that of several games and builds at once one makes the key, or a new one for a damaged file, and the
    // others take it.
    for (int i = 0; i < 100 && !(f = plat_fs_open(path, 1, NULL)); i++) plat_sleep_ms(20);   // Windows: the one that makes the file has it alone
    if (!f) return 0;
    const int lock = plat_file_lock(f, 5000);
#ifndef _WIN32
    if (chmod(path, 0600)) {}   // for this user alone, before the key is in it, a damaged file's too; a disk without owners has no such thing
#endif
    if (lock != PLAT_LOCK_TIMEOUT && !read_key(path, key) && plat_random(key, KEY) && !plat_file_set_size(f, 0) && plat_file_pwrite(f, key, KEY, 0) == KEY) plat_file_fsync(f);
    if (lock == PLAT_LOCK_OK) plat_file_unlock(f);
    plat_file_close(f);
    return read_key(path, key);
}

// HMAC-SHA256 (RFC 2104) of a text in two parts. A note's is the module's hash and the note; the key's own name is of a shorter one.
static int mac(const char *first, size_t len, const char *text, size_t n, char out[65]) {
    char dir[1100], path[1300];
    uint8_t key[KEY], pad[BLOCK], in[32];
    if (!where(dir, path) || !read_key(path, key)) return 0;
    Sha256 s;
    for (int i = 0; i < BLOCK; i++) pad[i] = 0x36 ^ (i < KEY ? key[i] : 0);
    sha256_init(&s), sha256_update(&s, pad, BLOCK), sha256_update(&s, first, len), sha256_update(&s, text, n), sha256_final(&s, in);
    uint8_t outer[BLOCK + 32];
    for (int i = 0; i < BLOCK; i++) outer[i] = pad[i] ^ 0x36 ^ 0x5c;
    memcpy(outer + BLOCK, in, 32);
    wasm_hash(outer, sizeof outer, out);
    return 1;
}

int wasm_key_note(const char *sha, char name[WASM_NOTE_NAME]) {
    char id[65];
    return mac("name", 4, "", 0, id) && snprintf(name, WASM_NOTE_NAME, "%.64s-%.16s." WASM_LIB_EXT ".json", sha, id) < WASM_NOTE_NAME;
}

size_t wasm_key_sign(const char sha[65], char *note, size_t cap) {
    char hex[65];
    const size_t n = strlen(note);
    if (!mac(sha, 64, note, n, hex)) return 0;
    const int more = snprintf(note + n, cap - n, SIGNED "%s\"}", hex);
    return more > 0 && (size_t)more < cap - n ? n + (size_t)more : 0;
}

int wasm_key_signed(const char *sha, const char *note, size_t n) {
    enum { MARK = sizeof SIGNED - 1, TAIL = MARK + 64 + 2 };
    char hex[65];
    if (strlen(sha) != 64 || n <= TAIL) return 0;
    const char *at = note + n - TAIL;
    return !memcmp(at, SIGNED, MARK) && !memcmp(at + MARK + 64, "\"}", 2) && mac(sha, 64, note, n - TAIL, hex) && !memcmp(at + MARK, hex, 64);
}
