/* effect_params — see effect_params.h. */
#include "effect_params.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LEVELS 100
#define LINE_ROOM 64u

/* What Processor::Configure reads for every algorithm (the shared output
 * stage and the wet/dry blend), offered last on each effect. */
#define OUTPUT_PARAMS \
    {"wet", "Effect amount", "", 0.0f, 1.0f, 1.0f, 0.05f}, \
    {"treble_shelf_db", "Treble lift", "dB", 0.0f, 12.0f, 6.0f, 0.5f}, \
    {"bass_level", "Bass level", "", 0.2f, 1.0f, 1.0f, 0.05f}

#define SURROUND_PARAMS \
    {"surround_gain", "Surround level", "", 0.0f, 2.0f, 1.0f, 0.05f}, \
    {"dimension", "Front to back", "", -1.0f, 1.0f, 0.0f, 0.05f}

static const struct effect effects[] = {
    {"none", "None", 0, {{0}}},
    {"matrix_surround", "Matrix surround", 5, {SURROUND_PARAMS, OUTPUT_PARAMS}},
    {"matrix_steer", "Matrix steer", 7,
     {SURROUND_PARAMS,
      {"centre_width", "Centre width", "", 0.0f, 1.0f, 0.3f, 0.05f},
      {"panorama", "Panorama", "", 0.0f, 1.0f, 0.0f, 0.05f},
      OUTPUT_PARAMS}},
    {"echo_widener", "Echo widener", 4, {{"stft_expand", "Stage width", "", 0.0f, 1.0f, 0.4f, 0.05f}, OUTPUT_PARAMS}},
    {"experimental", "Experimental", 6,
     {{"ambience_spread", "Ambience spread", "", 0.0f, 2.0f, 1.0f, 0.05f},
      {"ambience_depth", "Distance", "", 0.5f, 2.0f, 1.0f, 0.05f},
      {"direct_spread", "Direct sound spread", "", 0.0f, 1.0f, 0.0f, 0.05f},
      OUTPUT_PARAMS}},
    {"spectralx", "SpectralX", 4, {{"spatial_mix", "Cross-feed", "", 0.0f, 1.0f, 0.35f, 0.05f}, OUTPUT_PARAMS}},
};

#define EFFECTS (sizeof effects / sizeof effects[0])

uint32_t effects_offered(void) {
    return (uint32_t)EFFECTS;
}

const struct effect *effect_at(uint32_t place) {
    return place < EFFECTS ? &effects[place] : NULL;
}

const struct effect *effect_named(const char *key) {
    for (uint32_t i = 0; key != NULL && i < EFFECTS; i++) {
        if (strcmp(effects[i].key, key) == 0) {
            return &effects[i];
        }
    }
    return NULL;
}

uint32_t effect_param_place(const struct effect *e, const char *key) {
    uint32_t i = 0;
    while (key != NULL && i < e->params && strcmp(e->param[i].key, key) != 0) {
        i++;
    }
    return key != NULL ? i : e->params;
}

bool effect_param_takes(const struct effect_param *p, float v) {
    return v >= p->min && v <= p->max; /* NaN fails both */
}

/* A number brought inside the range (NaN is not a number: not for here). */
static float within(const struct effect_param *p, float v) {
    return v < p->min ? p->min : (v > p->max ? p->max : v);
}

int32_t effect_param_level(const struct effect_param *p, float v) {
    return (int32_t)lroundf((within(p, v) - p->min) / (p->max - p->min) * (float)LEVELS);
}

float effect_param_at_level(const struct effect_param *p, int32_t level) {
    float part = (float)(level < 0 ? 0 : (level > LEVELS ? LEVELS : level)) / (float)LEVELS;
    float steps = roundf(part * (p->max - p->min) / p->step);
    return within(p, p->min + steps * p->step);
}

uint32_t effect_param_word(float v) {
    uint32_t word;
    memcpy(&word, &v, sizeof word);
    return word;
}

bool effect_param_from_word(const struct effect_param *p, uint32_t word, float *v) {
    float said;
    memcpy(&said, &word, sizeof said);
    if (isnan(said)) {
        return false;
    }
    *v = within(p, said); /* an infinity is past an end: brought to it */
    return true;
}

void effect_param_knob_text(float v, char out[EFFECT_TEXT_ROOM]) {
    snprintf(out, EFFECT_TEXT_ROOM, "%.9g", (double)v);
}

void effect_param_shown_text(const struct effect_param *p, float v, char out[EFFECT_TEXT_ROOM]) {
    snprintf(out, EFFECT_TEXT_ROOM, "%.2f%s%s", (double)v, p->unit[0] != '\0' ? " " : "", p->unit);
}

void effect_choice_defaults(struct effect_choice *c, const struct effect *e) {
    memset(c, 0, sizeof *c);
    c->effect = e != NULL ? e : &effects[0];
    for (uint32_t i = 0; i < c->effect->params; i++) {
        c->value[i] = c->effect->param[i].def;
    }
}

bool effect_choice_take_words(struct effect_choice *c, const uint32_t *words) {
    bool changed = false;
    for (uint32_t i = 0; i < c->effect->params; i++) {
        float v = c->value[i];
        if (effect_param_from_word(&c->effect->param[i], words[i], &v) && v != c->value[i]) {
            c->value[i] = v;
            changed = true;
        }
    }
    return changed;
}

/* A whole number of the file: nothing before it, nothing after it. */
static bool number_of(const char *text, float *v) {
    char *end = NULL;
    *v = strtof(text, &end);
    return text[0] != '\0' && text[0] != ' ' && text[0] != '\t' && end != text && *end == '\0';
}

/* `<param>=<number>` taken into the choice: false for a parameter the
 * effect has not, or a value it does not take. */
static bool take_value(struct effect_choice *c, const char *key, const char *number) {
    uint32_t place = effect_param_place(c->effect, key);
    float v;
    if (place >= c->effect->params || !number_of(number, &v) || !effect_param_takes(&c->effect->param[place], v)) {
        return false;
    }
    c->value[place] = v;
    return true;
}

/* One line of the file taken into the choice (`named`: the effect line was
 * seen): false for one that is neither a comment nor a setting it knows. */
static bool take_line(struct effect_choice *c, char *line, bool *named) {
    char *equals = strchr(line, '=');
    if (line[0] == '\0' || line[0] == '#') {
        return true;
    }
    if (equals == NULL) {
        return false;
    }
    *equals = '\0';
    if (strcmp(line, "effect") != 0) {
        return *named && take_value(c, line, equals + 1);
    }
    if (*named || effect_named(equals + 1) == NULL) {
        return false; /* said twice, or no such effect */
    }
    effect_choice_defaults(c, effect_named(equals + 1));
    *named = true;
    return true;
}

/* The next line of `text` copied into `line` without its end; where the
 * one after it starts, or NULL for a line longer than LINE_ROOM. */
static const char *next_line(const char *text, char line[LINE_ROOM]) {
    size_t n = strcspn(text, "\n");
    if (n >= LINE_ROOM) {
        return NULL;
    }
    memcpy(line, text, n);
    line[n] = '\0';
    return text[n] == '\n' ? text + n + 1u : text + n;
}

bool effect_choice_parse(const char *text, struct effect_choice *out) {
    char line[LINE_ROOM];
    bool named = false, sound = text != NULL;
    effect_choice_defaults(out, NULL);
    while (sound && *text != '\0') {
        text = next_line(text, line);
        sound = text != NULL && take_line(out, line, &named);
    }
    if (!sound || !named) {
        effect_choice_defaults(out, NULL);
    }
    return sound && named;
}

void effect_choice_at_start(const char *kept_text, const char *asked, struct effect_choice *out) {
    if (!effect_choice_parse(kept_text, out)) {
        effect_choice_defaults(out, effect_named(asked));
    }
}

size_t effect_choice_format(const struct effect_choice *c, char *out, size_t room) {
    int n = snprintf(out, room, "effect=%s\n", c->effect->key);
    size_t used = n > 0 ? (size_t)n : room;
    for (uint32_t i = 0; i < c->effect->params && used < room; i++) {
        n = snprintf(out + used, room - used, "%s=%.6g\n", c->effect->param[i].key, (double)c->value[i]);
        used += n > 0 ? (size_t)n : room;
    }
    return used < room ? used : 0;
}
