/* device_tap — a recording of exactly what soundd plays (the mix after its
 * chain, as s16 stereo at the device's rate), into a WAV file, while it goes
 * to the device it wraps. Each period is copied once it is complete (when the
 * engine asks for the next one, and at stop) into memory: nothing touches a
 * file while soundd plays, so recording cannot make it late. The file is
 * written at close; past DEVICE_TAP_SECONDS_MAX the recording stops. */
#ifndef SOUNDD_DEVICE_TAP_H
#define SOUNDD_DEVICE_TAP_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "ports.h"

#define DEVICE_TAP_SECONDS_MAX 60u

struct device_tap {
    struct soundd_device inner, outer; /* outer: what the engine is given */
    FILE *file;
    int16_t *memory;    /* the recording so far, DEVICE_TAP_SECONDS_MAX long */
    uint64_t capacity;  /* frames it holds */
    uint64_t pending;   /* the period handed out last, written when complete */
    bool has_pending;
    uint64_t frames;    /* recorded so far */
};

/* outer wraps inner and records into a new WAV file at path. 0, or -1 (errno). */
int device_tap_open(struct device_tap *t, const struct soundd_device *inner, const char *path);

/* The WAV's sizes written; the file closed. */
void device_tap_close(struct device_tap *t);

#endif
