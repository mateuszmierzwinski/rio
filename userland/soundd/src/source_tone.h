/* source_tone — a sine as a source: the server's own test signal, until
 * programs' streams arrive (X1.4). Left at hz, right a fifth up. */
#ifndef SOUNDD_SOURCE_TONE_H
#define SOUNDD_SOURCE_TONE_H

#include "ports.h"

struct tone {
    double phase_l, phase_r, step_l, step_r;
    float amplitude;
};

void source_tone_init(struct tone *t, struct soundd_source *s, double hz, uint32_t rate, float amplitude);

#endif
