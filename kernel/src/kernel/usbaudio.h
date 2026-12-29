/* usbaudio — USB sound devices as `/dev/pcm1`… to play through and
 * `/dev/mic1`… to record from (plan K10.2).
 *
 * The class's bytes are core/usbaudio.h's; the isochronous endpoints are
 * the xHCI driver's. Here they are joined to a holder's ring
 * (kernel/pcmdev.h) by a thread that, each two milliseconds, copies a
 * millisecond of the ring into each packet going out, a few packets ahead
 * of the controller, and each packet that came in into the ring. The
 * periods counted are of what was really sent or received.
 *
 * USBAUDIO_MAX devices at once (a sound card, a headset and a webcam's
 * microphones: Matt's bench, 2026-12-29). A device takes the first place
 * nothing is plugged into: place 1 is `/dev/pcm1` and `/dev/mic1`. Played:
 * signed 16-bit stereo. Recorded: 16-bit in one or two channels, given to
 * the holder as stereo. A node stays once made and answers ENODEV while
 * nothing is plugged into its place. */
#ifndef MINIKERN_KERNEL_USBAUDIO_H
#define MINIKERN_KERNEL_USBAUDIO_H

#include <stdbool.h>
#include <stdint.h>

#define USBAUDIO_MAX 3u

/* Looks at enumerated device `device`: when it is a sound device this can
 * play through or record from and there is a place, it is taken. KERR_OK then, KERR_NOENT
 * for any other device, KERR_BUSY when it is taken already or every place is. */
int usbaudio_attach(uint32_t device);

/* The device was pulled out: true when it was one of these (what plays
 * stops, and the next start answers ENODEV). */
bool usbaudio_gone(uint32_t device);

/* `/proc/usbaudio`: what was found and how it has gone. */
uint32_t usbaudio_text(char *out, uint32_t room);

#endif
