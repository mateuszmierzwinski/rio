#include "conf.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void conf_default(struct conf *c) {
    memset(c, 0, sizeof *c);
    c->volume = CONF_VOLUME_DEFAULT;
    c->eq.on = true;
}

/* A number at the start of `text` into *out, and the text after it; NULL
 * (and *out as it was) when no finite number stands there. */
static const char *a_number(const char *text, float *out) {
    char *end;
    double v = strtod(text, &end);
    if (end == text || !isfinite(v)) {
        return NULL;
    }
    *out = (float)(v > 1e6 ? 1e6 : v < -1e6 ? -1e6 : v); /* far past any setting, and a float holds it */
    return end;
}

static void take_the_volume(struct conf *c, const char *value) {
    float v;
    if (a_number(value, &v) != NULL) {
        c->volume = v <= 0.0f ? 0 : v >= (float)CONF_VOLUME_MAX ? CONF_VOLUME_MAX : (uint32_t)(v + 0.5f);
    }
}

static void take_the_switch(struct conf *c, const char *value) {
    if (strcmp(value, "on") == 0 || strcmp(value, "off") == 0) {
        c->eq.on = value[1] == 'n';
    }
}

static void take_the_preamp(struct conf *c, const char *value) {
    float v;
    if (a_number(value, &v) != NULL) {
        c->eq.preamp_db = equaliser_clamp_db(v);
    }
}

/* The bands' numbers one after another: those that are there, in order. */
static void take_the_bands(struct conf *c, const char *value) {
    for (uint32_t b = 0; b < EQUALISER_BANDS && value != NULL; b++) {
        float v;
        value = a_number(value, &v);
        if (value != NULL) {
            c->eq.band_db[b] = equaliser_clamp_db(v);
        }
    }
}

/* What each key of the file sets. */
static const struct {
    const char *key;
    void (*take)(struct conf *c, const char *value);
} keys[] = {{"volume", take_the_volume}, {"equaliser", take_the_switch}, {"preamp", take_the_preamp}, {"bands", take_the_bands}};

/* One line, "key=value", given to the key's own reader. */
static void take_a_line(struct conf *c, char *line) {
    char *equals = strchr(line, '=');
    if (equals == NULL) {
        return;
    }
    *equals = '\0';
    for (size_t k = 0; k < sizeof keys / sizeof keys[0]; k++) {
        if (strcmp(line, keys[k].key) == 0) {
            keys[k].take(c, equals + 1);
        }
    }
}

/* The line's `n` bytes as a string without the blanks at its end; false for one too long to say anything. */
static bool copy_a_line(const char *from, size_t n, char line[CONF_LINE]) {
    if (n >= CONF_LINE) {
        return false;
    }
    memcpy(line, from, n);
    line[n] = '\0';
    n = strlen(line); /* a NUL byte in the file ends its line */
    while (n > 0 && (line[n - 1u] == '\r' || line[n - 1u] == ' ' || line[n - 1u] == '\t')) {
        line[--n] = '\0';
    }
    return true;
}

void conf_parse(struct conf *c, const char *text, size_t n) {
    char line[CONF_LINE];
    conf_default(c);
    for (size_t at = 0; text != NULL && at < n;) {
        const char *end = memchr(text + at, '\n', n - at);
        size_t length = end != NULL ? (size_t)(end - (text + at)) : n - at;
        if (copy_a_line(text + at, length, line)) {
            take_a_line(c, line);
        }
        at += length + 1u;
    }
}

size_t conf_format(const struct conf *c, char *out, size_t room) {
    const float *b = c->eq.band_db;
    int n = snprintf(out, room,
                     "# rio-music: the volume and the equaliser, written when they change\n"
                     "volume=%u\nequaliser=%s\npreamp=%.1f\nbands=%.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f %.1f\n",
                     c->volume > CONF_VOLUME_MAX ? CONF_VOLUME_MAX : c->volume, c->eq.on ? "on" : "off",
                     (double)equaliser_clamp_db(c->eq.preamp_db), (double)equaliser_clamp_db(b[0]), (double)equaliser_clamp_db(b[1]),
                     (double)equaliser_clamp_db(b[2]), (double)equaliser_clamp_db(b[3]), (double)equaliser_clamp_db(b[4]),
                     (double)equaliser_clamp_db(b[5]), (double)equaliser_clamp_db(b[6]), (double)equaliser_clamp_db(b[7]),
                     (double)equaliser_clamp_db(b[8]), (double)equaliser_clamp_db(b[9]));
    return n > 0 ? (size_t)n : 0;
}
