#include "source_tone.h"

#include <math.h>

#define TWO_PI 6.28318530717958647692

static double advance(double phase, double step) {
    phase += step;
    return phase >= TWO_PI ? phase - TWO_PI : phase;
}

static size_t tone_pull(void *self, float *out, size_t frames) {
    struct tone *t = self;
    for (size_t i = 0; i < frames; i++) {
        out[2 * i] = t->amplitude * (float)sin(t->phase_l);
        out[2 * i + 1] = t->amplitude * (float)sin(t->phase_r);
        t->phase_l = advance(t->phase_l, t->step_l);
        t->phase_r = advance(t->phase_r, t->step_r);
    }
    return frames;
}

void source_tone_init(struct tone *t, struct soundd_source *s, double hz, uint32_t rate, float amplitude) {
    *t = (struct tone){.step_l = TWO_PI * hz / rate, .step_r = TWO_PI * hz * 1.5 / rate, .amplitude = amplitude};
    *s = (struct soundd_source){.self = t, .pull = tone_pull, .gain = 1.0f};
}
