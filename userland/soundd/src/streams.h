/* streams — programs' sound into soundd, in shared memory (plan E3.2).
 *
 * The named area core.servers.audio.playback (plan X1.4) holds this: a header,
 * then STREAMS_SLOTS slots, each one program's stream: a ring of signed
 * 16-bit frames it writes at its own rate, and two counters. A program claims a
 * free slot with a compare-and-swap, writes frames and moves `written`; soundd
 * reads them each period and moves `read`. Each side waits on a futex word the
 * other bumps (shared futexes, keyed by the area): `data_wake` when the ring
 * was empty, `space_wake` when it was full.
 *
 * **Everything in here is another program's**: soundd reads a slot's numbers
 * once a period, checks them (a rate it can resample, a channel count, counters
 * no further apart than the ring), and never trusts what it read twice. */
#ifndef SOUNDD_STREAMS_H
#define SOUNDD_STREAMS_H

#include <stdatomic.h>
#include <stdint.h>

#define STREAMS_NAME "core.servers.audio.playback"
#define STREAMS_DEVICE "/dev/area/" STREAMS_NAME
#define STREAMS_MAGIC 0x41494f52u /* "RIOA" */
#define STREAMS_VERSION 1u
#define STREAMS_SLOTS 16u
#define STREAMS_RING_FRAMES 8192u /* 170 ms at 48 kHz: a program's cushion */

enum stream_state {
    STREAM_FREE = 0,
    STREAM_CLAIMED = 1, /* being set up by its program */
    STREAM_PLAYING = 2,
    STREAM_CLOSED = 3,  /* its program is done: soundd plays out what is left, then frees it */
};

struct stream_slot {
    _Atomic uint32_t state;
    uint32_t pid;      /* the program's, so a dead one's slot is taken back */
    uint32_t rate;     /* frames a second */
    uint32_t channels; /* 1 or 2 */
    float gain;        /* 0..1 */
    _Atomic uint32_t written, read; /* frames, counting on past 2^32 */
    _Atomic uint32_t data_wake, space_wake; /* futex words */
    _Atomic uint32_t paused;  /* nonzero: soundd plays silence and takes nothing (libpulse's cork) */
    _Atomic uint32_t flushes; /* bumped by the program: soundd drops what is queued (libpulse's flush) */
    uint32_t reserved[5];
    int16_t ring[STREAMS_RING_FRAMES * 2u];
};

struct streams_area {
    uint32_t magic, version;
    uint32_t rate;          /* the device's */
    uint32_t period_frames;
    _Atomic uint32_t server; /* soundd's pid while it runs, 0 otherwise */
    uint32_t reserved[11];
    struct stream_slot slot[STREAMS_SLOTS];
};

#endif
