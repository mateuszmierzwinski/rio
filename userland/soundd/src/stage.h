/* stage — one step of a chain the sound goes through (plan E3.2; the draft's
 * §4), and the chain.
 *
 * A stage is configured off the real-time path, where it may allocate, and
 * then processes interleaved float blocks in place on it, where it must not
 * allocate, lock or wait. Chains sit per device and per stream (Matt,
 * 2026-12-21). C, so that a stage can be C or C++: AudioLogic is one. */
#ifndef SOUNDD_STAGE_H
#define SOUNDD_STAGE_H

#include <stdint.h>

struct soundd_stage {
    const char *name; /* "gain", "audiologic": what `set` addresses */
    void *self;
    int (*configure)(void *self, uint32_t rate, uint32_t channels); /* 0, or -1: it cannot run so */
    void (*process)(void *self, float *interleaved, uint32_t frames);
    uint32_t (*latency)(const void *self);                          /* frames it delays */
    int (*set)(void *self, const char *key, const char *value);     /* 0, or -1: no such knob or value */
    void (*destroy)(void *self);
};

#define CHAIN_STAGES_MAX 8u

struct chain {
    struct soundd_stage stage[CHAIN_STAGES_MAX];
    uint32_t count;
    uint32_t rate, channels; /* as configured; 0 before */
};

/* Appends a stage; the chain owns it from then (chain_destroy destroys it).
 * -1 when full or for a stage without process, configure or a name. */
int chain_add(struct chain *c, const struct soundd_stage *s);

/* Configures every stage; -1 at the first that refuses, and the chain is then
 * left unconfigured (it processes nothing). */
int chain_configure(struct chain *c, uint32_t rate, uint32_t channels);

/* Runs the block through every stage in order. An unconfigured chain leaves
 * the block as it is. */
void chain_process(const struct chain *c, float *interleaved, uint32_t frames);

/* The delay of the whole chain, in frames. */
uint32_t chain_latency(const struct chain *c);

/* A knob of the stage named `stage`; -1 when no stage of the chain has the
 * name, or it refuses. */
int chain_set(struct chain *c, const char *stage, const char *key, const char *value);

void chain_destroy(struct chain *c);

#endif
