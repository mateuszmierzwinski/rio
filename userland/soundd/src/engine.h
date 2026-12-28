/* engine — one device's timeline (plan E3.2, the draft's §3): each period, the
 * sources are pulled and mixed, the device's chain runs, and the period is
 * written into the device's ring ahead of what it plays. */
#ifndef SOUNDD_ENGINE_H
#define SOUNDD_ENGINE_H

#include <stdint.h>

#include "ports.h"
#include "stage.h"

#define ENGINE_SOURCES_MAX 16u
#define ENGINE_PERIOD_MAX 8192u

#define ENGINE_UNDERRUNS_KEPT 8u

struct engine_stats {
    uint64_t periods;   /* written */
    uint64_t played;    /* the device's count */
    uint64_t underruns; /* periods the device played before they were written */
    uint64_t short_sources; /* pulls that came back short */
    uint64_t silent_periods; /* written as zeroes without the mix going through the chain */
    float peak;         /* the loudest sample of the mix, after the chain */
    /* With a clock (engine.clock): when the first underruns came (seconds
     * into the run), the slowest a period took to fill, and the longest the
     * device's wait took past a period (late wakes show here). */
    double underrun_at[ENGINE_UNDERRUNS_KEPT];
    double worst_fill, worst_wait;
};

struct engine {
    struct soundd_device *device;
    struct chain *chain;
    struct soundd_source *source[ENGINE_SOURCES_MAX];
    uint32_t sources;
    struct engine_stats stats;
    /* Called once a period, after the device said one was played: the
     * streams' slots are tended there. NULL: nothing. */
    void (*between)(void *ctx);
    void *between_ctx;
    double (*clock)(void); /* seconds; NULL: the times above are not kept */
    uint32_t quiet_for; /* periods in a row whose mix, before the chain, was all zeroes */
    double started;
    float mix[2u * ENGINE_PERIOD_MAX], scratch[2u * ENGINE_PERIOD_MAX];
};

/* -1 for a device whose period is past ENGINE_PERIOD_MAX or not stereo-sized,
 * or a chain that does not take the device's rate. */
int engine_init(struct engine *e, struct soundd_device *device, struct chain *chain);

/* -1 when ENGINE_SOURCES_MAX are there already. */
int engine_add_source(struct engine *e, struct soundd_source *s);

/* How many silent periods the chain still gets after the last sound (a second at 10 ms a period):
 * whatever a stage keeps of the past (a filter's tail) has died away by then. */
#define ENGINE_QUIET_BEFORE_REST 100u

/* Writes the next period: mix, chain, s16, into the device's ring. **With nothing playing the chain
 * rests**: once the mix has been all zeroes for ENGINE_QUIET_BEFORE_REST periods, a period is
 * written as zeroes and no stage runs, until a source has something again. The daemon runs all day
 * and plays seldom; the chain on silence was a sixteenth of a processor, for ever. */
void engine_fill_period(struct engine *e);

/* Fills the ring, starts the device, and keeps it fed for `periods` periods
 * (0: until the device fails). -1 when it failed. */
int engine_run(struct engine *e, uint64_t periods);

#endif
