#include "core/proclabels.h"

#include <stddef.h>

static const struct {
    uint32_t label;
    const char *name;
} names[] = {
    {PROCLABEL_DISPLAY, "display"},
    {PROCLABEL_DISPLAY_READER, "display-reader"},
    {PROCLABEL_LISTENER, "listener"},
    {PROCLABEL_DESKTOP, "desktop"},
};

#define NAME_COUNT (sizeof names / sizeof names[0])
#define MARK "desktop"
#define MARK_LEN 7u

uint32_t proclabels_of(const struct proclabel_facts *facts) {
    uint32_t labels = 0;
    if (facts->display_written) {
        labels |= PROCLABEL_DISPLAY;
    } else if (facts->display_read) {
        labels |= PROCLABEL_DISPLAY_READER;
    }
    labels |= facts->listening ? PROCLABEL_LISTENER : 0u;
    labels |= facts->desktop ? PROCLABEL_DESKTOP : 0u;
    return labels;
}

bool proclabels_pause_on_unplug(uint32_t labels) {
    return (labels & (PROCLABEL_DISPLAY | PROCLABEL_DESKTOP)) != 0u;
}

/* Copies one name and its newline when the whole line fits; a line that
 * does not fit is left out, so the text never ends half a word. */
static uint32_t put_line(const char *name, char *out, uint32_t at, uint32_t room) {
    uint32_t n = 0;
    while (name[n] != '\0') {
        n++;
    }
    if (at + n + 1u > room) {
        return at;
    }
    for (uint32_t i = 0; i < n; i++) {
        out[at + i] = name[i];
    }
    out[at + n] = '\n';
    return at + n + 1u;
}

uint32_t proclabels_format(uint32_t labels, char *out, uint32_t room) {
    uint32_t at = 0;
    for (size_t i = 0; i < NAME_COUNT; i++) {
        if ((labels & names[i].label) != 0u) {
            at = put_line(names[i].name, out, at, room);
        }
    }
    return at;
}

/* Whether text[from..from+MARK_LEN) is the mark and nothing but a newline
 * follows it. */
static bool is_the_mark(const char *text, uint32_t n, uint32_t from) {
    if (n > 0u && text[n - 1u] == '\n') {
        n--;
    }
    if (n - from != MARK_LEN) {
        return false;
    }
    for (uint32_t i = 0; i < MARK_LEN; i++) {
        if (text[from + i] != MARK[i]) {
            return false;
        }
    }
    return true;
}

bool proclabels_parse_mark(const char *text, uint32_t n, bool *desktop) {
    bool off = n > 0u && text[0] == '-';
    if (n == 0u || n > MARK_LEN + 2u || !is_the_mark(text, n, off ? 1u : 0u)) {
        return false;
    }
    *desktop = !off;
    return true;
}
