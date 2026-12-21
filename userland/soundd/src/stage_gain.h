/* stage_gain — volume as a stage: `set gain <dB>`, -96 (silence) to +12. */
#ifndef SOUNDD_STAGE_GAIN_H
#define SOUNDD_STAGE_GAIN_H

#include "stage.h"

/* 0 with *out filled, -1 without memory. Starts at 0 dB. */
int stage_gain_create(struct soundd_stage *out);

/* dB as a factor; -96 dB and below is silence (0). */
float stage_gain_factor(float db);

/* "<number>" in dB, within -96..+12: 0 and *db; -1 for anything else. */
int stage_gain_parse(const char *text, float *db);

#endif
