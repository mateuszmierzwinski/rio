/* device_pcm — a soundd_device on minikern's /dev/pcmN (kernel/src/kernel/pcmdev.h):
 * the ring mapped, the kernel's period count read. */
#ifndef SOUNDD_DEVICE_PCM_H
#define SOUNDD_DEVICE_PCM_H

#include "ports.h"

struct pcm {
    int fd;
    int16_t *ring;
    size_t ring_bytes;
    uint64_t interrupts; /* the kernel's, at stop */
};

/* Opens and sets up the device at `path`: 0 with *out filled, -1 with errno. */
int device_pcm_open(struct pcm *p, struct soundd_device *out, const char *path, uint32_t rate, uint32_t period_frames,
                    uint32_t periods);
void device_pcm_close(struct pcm *p);

#endif
