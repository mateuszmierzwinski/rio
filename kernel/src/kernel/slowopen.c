#include "kernel/slowopen.h"

#include <stdbool.h>

#include "lib/kfmt.h"

#define SLOW_NS 500000ull /* an open this long is worth a line */
#define PATHS 24u         /* the last slot takes every path past the others */
#define PATH_BYTES 48u

static struct {
    char path[PATH_BYTES];
    uint64_t count, ns, max_ns;
} paths[PATHS];

/* The path with each run of digits as one N, cut to fit. */
static void shape(const char *path, char out[PATH_BYTES]) {
    uint32_t o = 0;
    for (uint32_t i = 0; path[i] != '\0' && o < PATH_BYTES - 1u; i++) {
        bool digit = path[i] >= '0' && path[i] <= '9';
        if (!digit) {
            out[o++] = path[i];
        } else if (o == 0u || out[o - 1u] != 'N') {
            out[o++] = 'N';
        }
    }
    out[o] = '\0';
}

static bool same(const char *a, const char *b) {
    uint32_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

static uint32_t slot_of(const char *shaped) {
    uint32_t i = 0;
    while (i < PATHS - 1u && paths[i].count != 0u && !same(paths[i].path, shaped)) {
        i++;
    }
    if (paths[i].count == 0u) {
        for (uint32_t c = 0; c < PATH_BYTES; c++) {
            paths[i].path[c] = i < PATHS - 1u ? shaped[c] : (c == 0u ? '*' : '\0');
            if (shaped[c] == '\0') {
                break;
            }
        }
    }
    return i;
}

void slowopen_note(const char *path, uint64_t ns) {
    char shaped[PATH_BYTES];
    if (ns < SLOW_NS) {
        return;
    }
    shape(path, shaped);
    uint32_t i = slot_of(shaped);
    paths[i].count++;
    paths[i].ns += ns;
    paths[i].max_ns = ns > paths[i].max_ns ? ns : paths[i].max_ns;
}

void slowopen_forget(void) {
    for (uint32_t i = 0; i < PATHS; i++) {
        paths[i].count = 0;
        paths[i].ns = 0;
        paths[i].max_ns = 0;
        paths[i].path[0] = '\0';
    }
}

uint32_t slowopen_file(char *out, uint32_t room) {
    uint32_t at = 0;
    for (uint32_t i = 0; i < PATHS && paths[i].count != 0u && at < room; i++) {
        size_t n = kfmt_snprintf(out + at, room - at, "%s %llu %llu %llu\n", paths[i].path,
                                 (unsigned long long)paths[i].count, (unsigned long long)(paths[i].ns / 1000u),
                                 (unsigned long long)(paths[i].max_ns / 1000u));
        at += n < room - at ? (uint32_t)n : room - at;
    }
    return at;
}
