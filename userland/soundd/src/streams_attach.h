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
};

/* Attaches, resets the slots, says the server is up and adds a source a slot
 * to the engine. 0, or -1 with errno. */
int streams_serve(struct streams_server *s, struct engine *e, uint32_t rate, uint32_t period_frames);

/* Says the server is gone and lets go of the area. */
void streams_stop(struct streams_server *s);

#endif
