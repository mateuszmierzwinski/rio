#include "stage_gain.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define GAIN_DB_MIN (-96.0f)
#define GAIN_DB_MAX 12.0f

struct gain {
    float factor;
    uint32_t channels;
};

float stage_gain_factor(float db) {
    return db <= GAIN_DB_MIN ? 0.0f : powf(10.0f, db / 20.0f);
}

int stage_gain_parse(const char *text, float *db) {
    char *end = NULL;
    float v;
    if (text == NULL || isspace((unsigned char)*text) || *text == '\0') {
        return -1;
    }
    v = strtof(text, &end);
    if (*end != '\0' || !(v >= GAIN_DB_MIN && v <= GAIN_DB_MAX)) { /* NaN fails the range */
        return -1;
    }
    *db = v;
    return 0;
}

static int gain_configure(void *self, uint32_t rate, uint32_t channels) {
    (void)rate;
    ((struct gain *)self)->channels = channels;
    return channels == 0 ? -1 : 0;
}

static void gain_process(void *self, float *interleaved, uint32_t frames) {
    const struct gain *g = self;
    for (size_t i = 0; i < (size_t)frames * g->channels; i++) {
        interleaved[i] *= g->factor;
    }
}

static int gain_set(void *self, const char *key, const char *value) {
    float db;
    if (strcmp(key, "gain") != 0 || stage_gain_parse(value, &db) != 0) {
        return -1;
    }
    ((struct gain *)self)->factor = stage_gain_factor(db);
    return 0;
}

int stage_gain_create(struct soundd_stage *out) {
    struct gain *g = calloc(1, sizeof *g);
    if (g == NULL) {
        return -1;
    }
    g->factor = 1.0f;
    *out = (struct soundd_stage){.name = "gain", .self = g, .configure = gain_configure,
                                 .process = gain_process, .set = gain_set, .destroy = free};
    return 0;
}
