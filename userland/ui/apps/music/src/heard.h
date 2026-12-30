/* heard — the last moments of sound the Music player gave the sound server
 * (plan E4.15), kept so that the window's spectrum can be of what is heard
 * now and not of what was decoded a fraction of a second ahead: the server
 * still holds some frames, and the moment heard ends that many before the
 * last one written. Pure; the player guards it with its own lock. */
#ifndef RIO_MUSIC_HEARD_H
#define RIO_MUSIC_HEARD_H

#include <stdbool.h>
#include <stdint.h>

#define HEARD_FRAMES 16384u /* kept: more than the server's ring (8192) and a spectrum's window together */

struct heard {
    int16_t frame[HEARD_FRAMES * 2u]; /* stereo, a ring */
    uint64_t written;                 /* frames put in since the reset */
};

void heard_reset(struct heard *h);

/* `n` stereo frames after the ones before; of more than HEARD_FRAMES the last are kept. */
void heard_put(struct heard *h, const int16_t *frames, uint32_t n);

/* The `window` frames that end `queued` frames before the last one put in,
 * into `out` (stereo). False when they are not all there: fewer were put in
 * yet, or they are further back than is kept. */
bool heard_window(const struct heard *h, uint32_t queued, int16_t *out, uint32_t window);

#endif
