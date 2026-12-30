/* wave — what the Sound Recorder knows about sound that is not a device or
 * a window (plan E5.12): a WAV file's header written and read, the spectrum
 * of a moment of it for the window's bars, and the texts of its clock and of
 * a recording's name. Pure and host-tested. */
#ifndef RIO_RECORDER_WAVE_H
#define RIO_RECORDER_WAVE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define WAVE_HEADER 44u   /* bytes of the header this writes */
#define WAVE_WINDOW 1024u /* frames a spectrum is made from */
#define WAVE_BANDS 32u    /* bars: from 50 Hz to 16 kHz (or half the rate), each a like step in pitch */
#define WAVE_CLOCK 16u    /* "12:34.5" and its NUL, with room */
#define WAVE_NAME 48u     /* "recording-20261229-203000.wav" and its NUL, with room */

struct wave_format {
    uint32_t rate;
    uint32_t channels; /* 1 or 2 */
    uint32_t frames;
};

/* The header of a file of 16-bit samples in `f`'s shape. */
void wave_header(const struct wave_format *f, uint8_t out[WAVE_HEADER]);

/* A WAV file's shape read from its first `n` bytes: where its samples begin,
 * or 0 for what is no file of 16-bit PCM in one or two channels. `frames` is
 * what the file says, and never more than `n` bytes hold. */
size_t wave_parse(const uint8_t *bytes, size_t n, struct wave_format *f);

/* The spectrum of WAVE_WINDOW frames: each band's loudness from 0 (72 dB
 * under full scale, or less) to 1 (a full-scale tone). */
void wave_spectrum(const int16_t *frames, uint32_t channels, uint32_t rate, float bands[WAVE_BANDS]);

/* The frequency band `band` begins at (band WAVE_BANDS: where the last ends). */
float wave_band_edge(uint32_t band, uint32_t rate);

/* "0:03.2": `frames` at `rate` as minutes, seconds and tenths. */
void wave_clock(uint64_t frames, uint32_t rate, char out[WAVE_CLOCK]);

/* "recording-20261229-203000.wav" */
void wave_file_name(const struct tm *when, char out[WAVE_NAME]);

#endif
