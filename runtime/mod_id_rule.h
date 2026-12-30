#pragma once
// The rule for a mod's id, which is its folder's name in mods/. installer/mod_folders.py, valid_id, is the same.
#include <string.h>

// Whether Windows keeps the n characters at s for a device, in any case and whatever follows the first dot: con, NUL.x, com1.
static inline int mod_id_device(const char *s, size_t n) {
    char low[4];
    size_t stem = 0;
    while (stem < n && s[stem] != '.') stem++;
    if (stem != 3 && stem != 4) return 0;
    for (size_t i = 0; i < stem; i++) low[i] = s[i] >= 'A' && s[i] <= 'Z' ? (char)(s[i] + 32) : s[i];
    if (stem == 3) return !memcmp(low, "con", 3) || !memcmp(low, "prn", 3) || !memcmp(low, "aux", 3) || !memcmp(low, "nul", 3);
    return (!memcmp(low, "com", 3) || !memcmp(low, "lpt", 3)) && low[3] >= '0' && low[3] <= '9';
}

// a-z first, then a-z 0-9 . _ -, at most 64 characters, no dot at the end (Windows drops it, so "a." would be the folder of mod
// "a") and no device's name.
static inline int mod_id_valid(const char *s, size_t n) {
    if (!n || n > 64 || s[0] < 'a' || s[0] > 'z' || s[n - 1] == '.') return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '.' || s[i] == '_' || s[i] == '-')) return 0;
    return !mod_id_device(s, n);
}
