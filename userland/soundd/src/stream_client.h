/* stream_client — a program's side of soundd's streams (plan E3.2): attach to
 * the streams area (the program must be a member of its policy entry), claim
 * a slot, write frames, close. Writes wait while the ring is full, on the
 * slot's shared futex. */
#ifndef SOUNDD_STREAM_CLIENT_H
#define SOUNDD_STREAM_CLIENT_H

#include <stddef.h>
#include <stdint.h>

#include "streams.h"

struct stream_client {
    int fd;
    struct streams_area *area;
    struct stream_slot *slot;
    size_t bytes;
    uint32_t channels;
};

/* 0, or -1 with errno: EACCES not a member, ENOENT no server's area, EBUSY
 * every slot taken, EINVAL a rate or channel count it does not take. */
int stream_open(struct stream_client *c, const char *device, uint32_t rate, uint32_t channels, float gain);

/* Writes every frame (interleaved by the channels opened with), waiting for
 * room. 0, or -1 when the server is gone (its pid cleared) for a second. */
int stream_write(struct stream_client *c, const int16_t *frames, uint32_t n);

/* Whether soundd serves streams at `device`: 0 with its device rate and
 * period, or -1 with errno (as stream_open's). */
int stream_server_present(const char *device, uint32_t *rate, uint32_t *period_frames);

/* Up to n frames into the ring where it has room, never waiting; how many. */
uint32_t stream_write_some(struct stream_client *c, const int16_t *frames, uint32_t n);

/* Frames written and not yet taken by soundd. */
uint32_t stream_queued(const struct stream_client *c);

/* Pauses (soundd takes nothing and plays silence) or resumes the stream. */
void stream_pause(struct stream_client *c, int paused);

/* Asks soundd to drop every frame queued; it does at its next period. */
void stream_flush(struct stream_client *c);

/* Waits until soundd has taken every frame written (at most `seconds`). */
void stream_drain(struct stream_client *c, double seconds);

void stream_close(struct stream_client *c);

#endif
