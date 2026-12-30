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
#include <stddef.h>
#include <stdint.h>

#define STREAMS_NAME "core.servers.audio.playback"
#define STREAMS_DEVICE "/dev/area/" STREAMS_NAME
#define STREAMS_MAGIC 0x41494f52u /* "RIOA" */
#define STREAMS_VERSION 1u
#define STREAMS_SLOTS 16u
#define STREAMS_RING_FRAMES 8192u /* 170 ms at 48 kHz: a program's cushion */

#define STREAMS_EFFECT_PARAMS 8u /* the most parameters an effect has (effect_params.h's EFFECT_PARAMS_MAX) */

#define STREAMS_NAME_ROOM 16u
#define STREAMS_LEVEL_MAX 100u /* percent */

/* A level word is a volume a mixer set: 0 when nobody has (full), else the
 * percent + 1. Anything past that is nobody's doing and counts as not set. */
static inline uint32_t streams_level_word(uint32_t percent) {
    return (percent > STREAMS_LEVEL_MAX ? STREAMS_LEVEL_MAX : percent) + 1u;
}

static inline uint32_t streams_level_percent(uint32_t word) {
    return word == 0 || word > STREAMS_LEVEL_MAX + 1u ? STREAMS_LEVEL_MAX : word - 1u;
}

/* What a level word multiplies the sound by: the percent squared, so that
 * half the slider is nearer to half as loud to an ear. */
static inline float streams_level(uint32_t word) {
    float part = (float)streams_level_percent(word) / (float)STREAMS_LEVEL_MAX;
    return part * part;
}

/* An effect word names the device's 3D effect: 0 not said, else 1 + its
 * place here ("none" first, then AudioLogic's algorithms). NULL for a word
 * that names none. **The places are the area's layout and never move**:
 * deep_field keeps its word though it is no longer offered (effect_params.h
 * is the list a person chooses from; soundd plays a word for an effect that
 * is not offered as "none"). */
#define STREAMS_EFFECTS 7u
static inline const char *streams_effect(uint32_t word) {
    static const char *const name[STREAMS_EFFECTS] = {"none",         "matrix_surround", "matrix_steer", "echo_widener",
                                                      "experimental", "deep_field",      "spectralx"};
    return word >= 1u && word <= STREAMS_EFFECTS ? name[word - 1u] : NULL;
}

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
    _Atomic uint32_t volume;  /* a mixer's, for this program alone: a level word (streams_level); the program clears it when it opens */
    char name[STREAMS_NAME_ROOM]; /* the program's name for a mixer to show; another program's text, maybe without a NUL */
    int16_t ring[STREAMS_RING_FRAMES * 2u];
};

struct streams_area {
    uint32_t magic, version;
    uint32_t rate;          /* the device's */
    uint32_t period_frames;
    _Atomic uint32_t server; /* soundd's pid while it runs, 0 otherwise */
    _Atomic uint32_t master; /* a mixer's, for everything: a level word (streams_level) */
    _Atomic uint32_t effect; /* the device's 3D effect: an effect word (streams_effect); soundd says the one it started with, a mixer asks for another */
    uint32_t reserved[9];
    struct stream_slot slot[STREAMS_SLOTS];
    /* Added after the slots (plan E3.10), so that nothing before them moved:
     * a program built before they were there maps the area as it knew it and
     * never looks here; the version stays as it was for the same reason.
     * The effect's parameters, by their place in effect_params.h's table,
     * each a float's bits; the effect word of the effect they are meant
     * for; and a counter whoever changed one bumps after it. soundd takes
     * them only while they are meant for the effect it plays, so to ask for
     * another effect with values of its own: whose they are and the words,
     * the counter, then the effect word. soundd checks every word (they are
     * whatever a program stored) and says back the values it plays with. */
    _Atomic uint32_t effect_params_serial;
    _Atomic uint32_t effect_params_for;
    _Atomic uint32_t effect_param[STREAMS_EFFECT_PARAMS];
};

#define STREAMS_BYTES_BEFORE_E3_10 (64u + STREAMS_SLOTS * sizeof(struct stream_slot))
_Static_assert(offsetof(struct streams_area, slot) == 64u, "the area's header never changes size");
_Static_assert(offsetof(struct streams_area, effect_params_serial) == STREAMS_BYTES_BEFORE_E3_10,
               "what was added to the area starts where the area used to end");
_Static_assert(sizeof(struct streams_area) <= (1u << 20), "the area's policy gives it 1M (etc/rio/areas.d/10-audio.conf)");

#endif
