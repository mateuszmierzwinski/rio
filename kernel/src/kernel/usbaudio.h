/* usbaudio — USB sound devices as `/dev/pcm1` and `/dev/pcm2` (plan K10.2).
 *
 * The class's bytes are core/usbaudio.h's; the isochronous endpoint is the
 * xHCI driver's. Here the two are joined to the sound server's ring
 * (kernel/pcmdev.h): a thread copies a millisecond of the ring into each
 * packet, a few packets ahead of the controller, and counts what has been
 * sent as the periods played. Playback first; recording is not here yet.
 *
 * USBAUDIO_MAX devices at once (a sound card and a headset: Matt's bench,
 * 2026-12-29), each one that has a playback stream of signed 16-bit stereo.
 * A device takes the first place nothing is plugged into; a `/dev/pcm<n>`
 * stays once made and answers ENODEV while nothing is plugged into it. */
#ifndef MINIKERN_KERNEL_USBAUDIO_H
#define MINIKERN_KERNEL_USBAUDIO_H

#include <stdbool.h>
#include <stdint.h>

#define USBAUDIO_MAX 2u

/* Looks at enumerated device `device`: when it is a sound device this can
 * play through and there is a place, it is taken. KERR_OK then, KERR_NOENT
 * for any other device, KERR_BUSY when it is taken already or every place is. */
int usbaudio_attach(uint32_t device);

/* The device was pulled out: true when it was one of these (what plays
 * stops, and the next start answers ENODEV). */
bool usbaudio_gone(uint32_t device);

/* `/proc/usbaudio`: what was found and how it has gone. */
uint32_t usbaudio_text(char *out, uint32_t room);

#endif
