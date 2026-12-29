/* usbaudio — a USB sound device as `/dev/pcm1` (plan K10.2).
 *
 * The class's bytes are core/usbaudio.h's; the isochronous endpoint is the
 * xHCI driver's. Here the two are joined to the sound server's ring
 * (kernel/pcmdev.h): a thread copies a millisecond of the ring into each
 * packet, a few packets ahead of the controller, and counts what has been
 * sent as the periods played. Playback first; recording is not here yet.
 *
 * One device at a time: the first that has a playback stream of signed
 * 16-bit stereo. `/dev/pcm1` is there from the first such device on and
 * answers ENODEV while none is plugged in. */
#ifndef MINIKERN_KERNEL_USBAUDIO_H
#define MINIKERN_KERNEL_USBAUDIO_H

#include <stdbool.h>
#include <stdint.h>

/* Looks at enumerated device `device`: when it is a sound device this can
 * play through and none is in use, it is taken. KERR_OK then, KERR_NOENT for
 * any other device, KERR_BUSY when one is in use already. */
int usbaudio_attach(uint32_t device);

/* The device was pulled out: true when it was the one in use (what plays
 * stops, and the next start answers ENODEV). */
bool usbaudio_gone(uint32_t device);

/* `/proc/usbaudio`: what was found and how it has gone. */
uint32_t usbaudio_text(char *out, uint32_t room);

#endif
