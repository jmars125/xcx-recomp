// A read error partway through the picks file, for tests/avatar_beard_check.py's ioerr mode: runtime/avatar_beard.c is
// compiled once more with this file put first (-include), so its fgets and ferror are these. The first line after the
// picks file's first line reads, the next one fails as a device error would, and ferror then reports it.
#pragma once
#include <stdio.h>
#include <string.h>

static FILE *ioerr_file;   // the picks file while it is being read
static int ioerr_lines, ioerr_failed;

__attribute__((unused)) static char *ioerr_fgets(char *s, int n, FILE *f) {
    if (f == ioerr_file && ++ioerr_lines == 2) {
        ioerr_failed = 1;
        return NULL;
    }
    char *r = fgets(s, n, f);
    if (r && !strncmp(r, "xcx-facial-hair-sidecar", 23)) {
        ioerr_file = f;
        ioerr_lines = 0;
    }
    return r;
}

__attribute__((unused)) static int ioerr_ferror(FILE *f) {
    if (f == ioerr_file && ioerr_failed) {
        ioerr_file = NULL;   // the FILE is closed next, and a later one may get its address
        return 1;
    }
    return ferror(f);
}

#define fgets ioerr_fgets
#define ferror ioerr_ferror
