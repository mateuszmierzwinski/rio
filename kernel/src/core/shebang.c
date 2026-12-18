/* The `#!` line; the contract is in shebang.h. */
#include "core/shebang.h"

#include <stddef.h>

#include "core/errno.h"

bool shebang_is_script(const uint8_t *image, uint32_t size) {
    return image != NULL && size >= 2u && image[0] == '#' && image[1] == '!';
}

static bool blank(uint8_t c) {
    return c == ' ' || c == '\t';
}

/* The line's end (exclusive) after `#!`, or 0 when it is not a line this
 * runs: no newline within SHEBANG_LINE_MAX of a longer file, or a NUL. */
static uint32_t line_end(const uint8_t *image, uint32_t size) {
    uint32_t limit = size < SHEBANG_LINE_MAX ? size : SHEBANG_LINE_MAX;
    for (uint32_t i = 2u; i < limit; i++) {
        if (image[i] == '\n') {
            return i;
        }
        if (image[i] == '\0') {
            return 0;
        }
    }
    return size <= SHEBANG_LINE_MAX ? size : 0u;
}

/* Copies [from, to) into `out` with its terminator; false when it does not fit. */
static bool take(const uint8_t *image, uint32_t from, uint32_t to, char *out) {
    if (to - from >= SHEBANG_PATH_MAX) {
        return false;
    }
    for (uint32_t i = from; i < to; i++) {
        out[i - from] = (char)image[i];
    }
    out[to - from] = '\0';
    return true;
}

/* The argument: the rest of the line, blanks trimmed at both ends. */
static int take_argument(const uint8_t *image, uint32_t at, uint32_t end, struct shebang *s) {
    while (at < end && blank(image[at])) {
        at++;
    }
    while (end > at && blank(image[end - 1u])) {
        end--;
    }
    s->has_arg = end > at;
    if (!s->has_arg) {
        s->arg[0] = '\0';
        return KERR_OK;
    }
    return take(image, at, end, s->arg) ? KERR_OK : KERR_NAMETOOLONG;
}

int shebang_parse(const uint8_t *image, uint32_t size, struct shebang *out) {
    struct shebang s;
    uint32_t end, at = 2u, stop;
    int rc;
    if (!shebang_is_script(image, size) || out == NULL || (end = line_end(image, size)) == 0u) {
        return KERR_NOEXEC;
    }
    while (at < end && blank(image[at])) {
        at++;
    }
    stop = at;
    while (stop < end && !blank(image[stop])) {
        stop++;
    }
    if (stop == at || image[at] != '/') {
        return KERR_NOEXEC; /* no interpreter, or a relative one */
    }
    if (!take(image, at, stop, s.interp)) {
        return KERR_NAMETOOLONG;
    }
    rc = take_argument(image, stop, end, &s);
    if (rc == KERR_OK) {
        *out = s;
    }
    return rc;
}
