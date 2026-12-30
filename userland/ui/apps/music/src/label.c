#include "label.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#define LONGEST_MS (100ll * 3600000ll - 1000ll) /* 99:59:59 */

void label_clock(int64_t ms, char out[LABEL_CLOCK]) {
    int64_t seconds = (ms > LONGEST_MS ? LONGEST_MS : ms) / 1000;
    if (ms < 0) {
        snprintf(out, LABEL_CLOCK, "--:--");
    } else if (seconds >= 3600) {
        snprintf(out, LABEL_CLOCK, "%d:%02d:%02d", (int)(seconds / 3600), (int)(seconds / 60 % 60), (int)(seconds % 60));
    } else {
        snprintf(out, LABEL_CLOCK, "%d:%02d", (int)(seconds / 60), (int)(seconds % 60));
    }
}

const char *label_file_name(const char *path) {
    const char *slash = strrchr(path, '/');
    return slash != NULL && slash[1] != '\0' ? slash + 1 : path;
}

/* Whether this byte continues a UTF-8 character begun before it. */
static bool continues(char byte) {
    return ((unsigned char)byte & 0xc0u) == 0x80u;
}

/* How many bytes a character that begins with this byte has. */
static size_t bytes_begun_by(unsigned char first) {
    return first >= 0xf0u ? 4u : first >= 0xe0u ? 3u : first >= 0xc0u ? 2u : 1u;
}

/* A character cut in half at the text's end is taken off. */
static void drop_half_a_character(char *text) {
    size_t n = strlen(text), first = n;
    while (first > 0 && continues(text[first - 1u])) {
        first--;
    }
    first = first > 0 ? first - 1u : 0;
    if (n - first < bytes_begun_by((unsigned char)text[first])) {
        text[first] = '\0';
    }
}

/* Control characters made '?', and what a cut left of a character taken off. */
static void make_showable(char *text, bool was_cut) {
    for (char *c = text; *c != '\0'; c++) {
        *c = (unsigned char)*c < 0x20u || *c == 0x7f ? '?' : *c;
    }
    if (was_cut) {
        drop_half_a_character(text);
    }
}

static bool has_text(const char *s) {
    return s != NULL && s[0] != '\0';
}

void label_title(const char *artist, const char *title, const char *path, char *out, size_t room) {
    int n;
    if (room == 0) {
        return;
    }
    if (has_text(title) && has_text(artist)) {
        n = snprintf(out, room, "%s - %s", artist, title);
    } else {
        n = snprintf(out, room, "%s", has_text(title) ? title : path != NULL ? label_file_name(path) : "");
    }
    make_showable(out, n < 0 || (size_t)n >= room);
}

/* How many bytes the first `chars` characters of the text take. */
static size_t bytes_of(const char *text, size_t chars) {
    size_t at = 0;
    for (; text[at] != '\0' && chars > 0; chars--) {
        at++;
        while (continues(text[at])) {
            at++;
        }
    }
    return at;
}

void label_cut(const char *text, size_t chars, char *out, size_t room) {
    size_t bytes = bytes_of(text, chars);
    snprintf(out, room, "%.*s%s", (int)bytes, text, text[bytes] == '\0' ? "" : "...");
}

size_t label_characters(const char *text) {
    size_t chars = 0;
    for (; *text != '\0'; text++) {
        chars += continues(*text) ? 0u : 1u;
    }
    return chars;
}

void label_band(double hz, char out[LABEL_SHORT]) {
    if (hz >= 1000.0) {
        snprintf(out, LABEL_SHORT, "%dk", (int)(hz / 1000.0 + 0.5));
    } else {
        snprintf(out, LABEL_SHORT, "%d", (int)hz);
    }
}

void label_db(float db, char out[LABEL_SHORT]) {
    float kept = !(db == db) ? 0.0f : db > 99.0f ? 99.0f : db < -99.0f ? -99.0f : db;
    int whole = (int)(kept < 0 ? kept - 0.5f : kept + 0.5f);
    snprintf(out, LABEL_SHORT, whole > 0 ? "+%d dB" : "%d dB", whole);
}
