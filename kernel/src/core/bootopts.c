/* Options from `/boot/cmdline.txt`, appended to the command line. See
 * `bootopts.h` for the shape accepted and why. */
#include "core/bootopts.h"

#include <stdbool.h>

#include "core/cmdline.h"
#include "core/errno.h"

#define PREFIX_LEN 9u /* strlen(BOOTOPTS_PREFIX) */

static size_t text_length(const char *s) {
    size_t n = 0;
    while (s[n] != '\0') {
        n++;
    }
    return n;
}

static bool is_blank(uint8_t c) {
    return c == ' ' || c == '\t';
}

/* The length of the file's one line: up to the first newline, a CR before
 * it dropped. KERR_INVAL when a byte of the line is not printable ASCII or
 * a blank, or anything but white space follows the line. */
static int one_line(const uint8_t *file, size_t len, size_t *line) {
    size_t n = 0;
    while (n < len && file[n] != '\n') {
        bool last_cr = file[n] == '\r' && (n + 1u == len || file[n + 1u] == '\n');
        if (!last_cr && !is_blank(file[n]) && (file[n] < 0x21u || file[n] > 0x7eu)) {
            return KERR_INVAL; /* NUL, a control byte, or not ASCII */
        }
        n++;
    }
    *line = n > 0 && file[n - 1u] == '\r' ? n - 1u : n;
    for (size_t i = n; i < len; i++) {
        if (!is_blank(file[i]) && file[i] != '\r' && file[i] != '\n') {
            return KERR_INVAL; /* a second line */
        }
    }
    return KERR_OK;
}

/* Whether a word starts with the prefix and names something after it. */
static bool is_ours(const char *w, size_t len) {
    const char *p = BOOTOPTS_PREFIX;
    if (len <= PREFIX_LEN) {
        return false;
    }
    for (size_t i = 0; i < PREFIX_LEN; i++) {
        if (w[i] != p[i]) {
            return false;
        }
    }
    return true;
}

/* The word's key (up to `=`) into `key`, NUL-terminated; false when it is
 * empty past the prefix or too long. */
static bool key_of(const char *w, size_t len, char key[BOOTOPTS_KEY_MAX + 1u]) {
    size_t n = 0;
    while (n < len && w[n] != '=') {
        if (n >= BOOTOPTS_KEY_MAX) {
            return false;
        }
        key[n] = w[n];
        n++;
    }
    key[n] = '\0';
    return n > PREFIX_LEN;
}

/* What one word of the file becomes; appended to `out` at `*at` when taken. */
static enum bootopts_note judge_word(const char *w, size_t len, char *out, size_t *at) {
    char key[BOOTOPTS_KEY_MAX + 1u];
    if (!is_ours(w, len)) {
        return BOOTOPTS_NOT_OURS;
    }
    if (!key_of(w, len, key)) {
        return BOOTOPTS_MALFORMED;
    }
    if (cmdline_has(out, key)) {
        return BOOTOPTS_ALREADY; /* the firmware's, or an earlier copy in the file */
    }
    if (*at > 0) {
        out[(*at)++] = ' ';
    }
    for (size_t i = 0; i < len; i++) {
        out[(*at)++] = w[i];
    }
    out[*at] = '\0';
    return BOOTOPTS_TAKEN;
}

/* Copies `base` into `out`; false when it does not fit. */
static bool start_with_base(const char *base, char *out, size_t room, size_t *at) {
    size_t n = text_length(base);
    if (room == 0 || n + 1u > room) {
        if (room > 0) {
            out[0] = '\0';
        }
        return false;
    }
    for (size_t i = 0; i <= n; i++) {
        out[i] = base[i];
    }
    *at = n;
    return true;
}

/* Walks the line's words (`line` bytes of `text`), each judged and noted. */
static void take_words(const char *text, size_t line, char *out, size_t *at,
                       bootopts_note_fn note, void *self) {
    size_t i = 0;
    while (i < line) {
        size_t start, len;
        enum bootopts_note what;
        while (i < line && is_blank((uint8_t)text[i])) {
            i++;
        }
        start = i;
        while (i < line && !is_blank((uint8_t)text[i])) {
            i++;
        }
        len = i - start;
        if (len == 0) {
            continue;
        }
        what = judge_word(text + start, len, out, at);
        if (note != NULL) {
            note(self, what, text + start, len);
        }
    }
}

int bootopts_merge(const char *base, const uint8_t *file, size_t len, char *out, size_t room,
                   bootopts_note_fn note, void *self) {
    size_t at = 0, line = 0;
    int rc;
    if (base == NULL || out == NULL || (file == NULL && len != 0)) {
        return KERR_INVAL;
    }
    if (!start_with_base(base, out, room, &at)) {
        return KERR_NOSPC;
    }
    if (len > BOOTOPTS_FILE_MAX) {
        return KERR_FBIG;
    }
    rc = one_line(file, len, &line);
    if (rc != KERR_OK) {
        return rc;
    }
    if (at + 1u + line + 1u > room) {
        return KERR_NOSPC; /* checked whole, so no word is ever cut */
    }
    take_words((const char *)file, line, out, &at, note, self);
    return KERR_OK;
}
