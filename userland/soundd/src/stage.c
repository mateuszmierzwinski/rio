#include "stage.h"

#include <stddef.h>
#include <string.h>

int chain_add(struct chain *c, const struct soundd_stage *s) {
    if (c->count >= CHAIN_STAGES_MAX || s->process == NULL || s->configure == NULL || s->name == NULL) {
        return -1;
    }
    c->stage[c->count++] = *s;
    return 0;
}

int chain_configure(struct chain *c, uint32_t rate, uint32_t channels) {
    c->rate = c->channels = 0;
    for (uint32_t i = 0; i < c->count; i++) {
        if (c->stage[i].configure(c->stage[i].self, rate, channels) != 0) {
            return -1;
        }
    }
    c->rate = rate;
    c->channels = channels;
    return 0;
}

void chain_process(const struct chain *c, float *interleaved, uint32_t frames) {
    if (c->rate == 0) {
        return;
    }
    for (uint32_t i = 0; i < c->count; i++) {
        c->stage[i].process(c->stage[i].self, interleaved, frames);
    }
}

uint32_t chain_latency(const struct chain *c) {
    uint32_t sum = 0;
    for (uint32_t i = 0; i < c->count; i++) {
        sum += c->stage[i].latency != NULL ? c->stage[i].latency(c->stage[i].self) : 0u;
    }
    return sum;
}

int chain_set(struct chain *c, const char *stage, const char *key, const char *value) {
    for (uint32_t i = 0; i < c->count; i++) {
        if (strcmp(c->stage[i].name, stage) == 0) {
            return c->stage[i].set != NULL ? c->stage[i].set(c->stage[i].self, key, value) : -1;
        }
    }
    return -1;
}

void chain_destroy(struct chain *c) {
    for (uint32_t i = 0; i < c->count; i++) {
        if (c->stage[i].destroy != NULL) {
            c->stage[i].destroy(c->stage[i].self);
        }
    }
    c->count = 0;
    c->rate = c->channels = 0;
}
