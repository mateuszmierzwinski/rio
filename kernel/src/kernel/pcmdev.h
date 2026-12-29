/* pcmdev — a sound output as `/dev/pcmN` (plan E3.1, the kernel's part of the
 * sound server in docs/audio/audio-server-draft.md §3).
 *
 * Thin on purpose: a ring the server maps, where the hardware reads in it,
 * and a wake each period. No mixing, no formats, no policy: those are the
 * server's. The ring is signed 16-bit stereo, left first, at a rate the device
 * takes. One holder at a time (`EBUSY`); root only, 0600.
 *
 *   ioctl PCM_SETUP  (struct pcm_setup)  rate, period frames, periods; the
 *                                         ring is made (zeroed) and mappable
 *   mmap  offset 0, MAP_SHARED           the ring, periods x period frames x 4
 *   ioctl PCM_START / PCM_STOP
 *   ioctl PCM_STATUS (struct pcm_status) periods played, where it reads, state
 *   read  8 bytes                         blocks until a period more was
 *                                         played: that count; poll says EPOLLIN
 *
 * The list the DMA controller follows is the kernel's and is never mapped: a
 * program that could write it could have the controller read or write any
 * memory. */
#ifndef MINIKERN_KERNEL_PCMDEV_H
#define MINIKERN_KERNEL_PCMDEV_H

#include <stdbool.h>
#include <stdint.h>

#include "core/types.h"

#define PCM_SETUP 0x40107001u  /* _IOW('p'-ish, 1, 16 bytes): our own numbers */
#define PCM_START 0x00007002u
#define PCM_STOP 0x00007003u
#define PCM_STATUS 0x80187004u /* _IOR, 24 bytes */

/* The ring's bounds are core/pcmcheck.h's: 64..8192 frames a period, 2..16
 * periods, 4 bytes a frame. */

#define PCM_STATE_SET_UP 1u
#define PCM_STATE_RUNNING 2u
#define PCM_STATE_FAILED 4u

struct pcm_setup {
    uint32_t rate;          /* frames a second */
    uint32_t period_frames;
    uint32_t periods;
    uint32_t frame_bytes;   /* out: 4 */
};

struct pcm_status {
    uint64_t periods_played;
    uint32_t offset_bytes;  /* where in the ring the hardware reads, by bursts */
    uint32_t state;         /* PCM_STATE_* */
    uint64_t interrupts;    /* the DMA controller's, served since the open */
};

/* The ring as the port is given it: the list's memory (the kernel's) and the
 * buffer's, both where the device finds them. */
struct pcm_ring {
    void *items;
    phys_t items_at;
    uint32_t items_bytes;
    phys_t buffer_at;
    uint32_t periods;
    uint32_t period_bytes;
};

/* The output, through the composition root. `serve` is called from its
 * interrupt (under the kernel lock) and from a reader that looks. */
struct pcm_port {
    bool (*takes_rate)(void *self, uint32_t rate);
    int (*start)(void *self, uint32_t rate, const struct pcm_ring *ring);
    int (*serve)(void *self, uint32_t *periods_done);
    uint32_t (*offset)(void *self);
    /* Stopping: `wind_down` lets it end by itself within a period or two,
     * `still_playing` says when it has, `stop` finishes (forcing it if it had
     * not). Not KERR_OK from `stop`: the device may still read and write the
     * ring's memory. */
    void (*wind_down)(void *self);
    bool (*still_playing)(void *self);
    int (*stop)(void *self);
    uint32_t interrupt; /* 0: none, readers look for themselves */
    bool capture;       /* sound coming in (a microphone): `/dev/mic<number>`, the ring written by the device */
    void *self;
};

/* `/dev/pcm<number>`: 0 is the board's jack, 1 to 3 USB sound devices; a port that
 * captures is `/dev/mic<number>` (1 to 3), read the same way: the count is of
 * periods recorded. KERR_BUSY
 * when that number is installed already, KERR_INVAL for a number there is
 * no room for. */
int pcmdev_install(uint32_t number, const struct pcm_port *port);

#endif
