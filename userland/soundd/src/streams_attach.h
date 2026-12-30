/* streams_attach — soundd's side of the streams area (plan E3.2): attached as
 * a member of core.servers.audio.playback, its header set, a source a slot,
 * and the slots tended between periods. The futex wake and the liveness check
 * are the system's, here; stream_source.c stays pure. */
#ifndef SOUNDD_STREAMS_ATTACH_H
#define SOUNDD_STREAMS_ATTACH_H

#include "engine.h"
#include "stream_source.h"

struct streams_server {
    int fd;
    struct streams_area *area;
    size_t bytes;
    struct stream_source source[STREAMS_SLOTS];
    /* A mixer asked for another 3D effect (the area's effect word changed to
     * one that names an effect): called between periods. `with_values`: it
     * stored the effect's parameters too (the words are meant for this
     * effect), to be read with streams_read_params; without, the effect
     * starts at its defaults. It answers with the name of the effect that
     * plays afterwards (another than was asked for is said in the area).
     * NULL: not followed. */
    const char *(*effect)(void *ctx, const char *algorithm, bool with_values);
    /* The parameters of the effect that plays were changed (the counter
     * moved, and the words are meant for it): called between periods, at most once in
     * STREAMS_PARAMS_EVERY of them. NULL: not followed. */
    void (*params)(void *ctx);
    void *effect_ctx;
    uint32_t effect_seen; /* the word last acted on */
    uint32_t params_seen; /* the counter last acted on */
    uint32_t params_rest; /* periods since the parameters were last looked at */
};

/* A drag in Settings stores a value at every step; each one taken rebuilds
 * the effect, so they are looked at this often (50 ms at 10 ms a period). */
#define STREAMS_PARAMS_EVERY 5u

/* Attaches, resets the slots, says the server is up and adds a source a slot
 * to the engine. 0, or -1 with errno. */
int streams_serve(struct streams_server *s, struct engine *e, uint32_t rate, uint32_t period_frames);

/* The area's effect word and parameter words followed, once: what `serve`
 * has the engine do between periods, after the slots were tended. A new
 * effect is asked for (`effect`), or else changed parameters of the one that
 * plays are (`params`). */
void streams_follow(struct streams_server *s);

/* Says in the area which 3D effect the device runs (by name; one the area
 * has no word for is left unsaid), for a mixer to show, and that the
 * parameter words are that effect's. */
void streams_say_effect(struct streams_server *s, const char *algorithm);

/* The parameter words as they are now, whatever a program stored: for
 * effect_choice_take_words to check. */
void streams_read_params(const struct streams_server *s, uint32_t words[STREAMS_EFFECT_PARAMS]);

/* Says in the area the values the effect plays with, for a mixer to show:
 * each word that was read as `read[i]` and is still that becomes
 * `played[i]` (one a mixer has stored over since is its newer wish, and is
 * left for the next look). */
void streams_say_params(struct streams_server *s, const uint32_t read[STREAMS_EFFECT_PARAMS],
                        const uint32_t played[STREAMS_EFFECT_PARAMS]);

/* Says the server is gone and lets go of the area. */
void streams_stop(struct streams_server *s);

#endif
