/* stage_audiologic — Matt's AudioLogic as a stage (plan E3.2, E3.3).
 *
 * Wraps audiologic::Processor with no change to its DSP: `configure` builds it
 * off the real-time path, `process` is its ProcessBlock. It runs at 48 kHz
 * stereo only (AudioLogic's rate is a constant), so it is a device chain's
 * stage, after the streams were resampled to the device. Knobs: `algorithm`
 * (the names below), and each parameter effect_params.h gives the algorithm
 * that runs, by its key with a number inside its range (`wet`, the
 * processed-vs-dry blend, is one every offered algorithm has). An algorithm
 * that is not offered there (deep_field) still runs, and has no knob. */
#ifndef SOUNDD_STAGE_AUDIOLOGIC_H
#define SOUNDD_STAGE_AUDIOLOGIC_H

#include "stage.h"

#ifdef __cplusplus
extern "C" {
#endif

/* AudioLogic's algorithms by name: matrix_surround, matrix_steer,
 * echo_widener, experimental, deep_field, spectralx. 0 and *out for a known
 * name, -1 otherwise or without memory. */
int stage_audiologic_create(const char *algorithm, struct soundd_stage *out);

/* Whether a name is one of the algorithms. */
int stage_audiologic_knows(const char *algorithm);

/* What a knob of the stage is set to now (the number its processor is, or
 * will be, configured with): 0 and *value, -1 for no such knob or a stage
 * that is not this one. */
int stage_audiologic_knob(const struct soundd_stage *stage, const char *key, float *value);

#ifdef __cplusplus
}
#endif

#endif
