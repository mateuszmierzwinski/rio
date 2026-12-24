/* mixer — the sound server's volumes, seen and set from outside it: the
 * master, each playing program's own, and the device's 3D effect. They live
 * in the streams area (soundd's streams.h), which soundd reads every period;
 * a mixer only stores words there.
 *
 * The area is shared with every program that plays: a name in it is another
 * program's text, a state or a level whatever somebody stored. All of it is
 * read once and checked. */
#ifndef RIO_SETTINGS_MIXER_H
#define RIO_SETTINGS_MIXER_H

#include <stdbool.h>
#include <stdint.h>

#include "streams.h"

#define MIXER_NAME_ROOM 24u

/* One program playing now. */
struct mixer_stream {
    uint32_t slot;
    uint32_t percent;           /* its volume, 0..100 */
    char name[MIXER_NAME_ROOM]; /* its name, printable; "Program <pid>" when it gave none */
};

/* The area mapped, for a program the area's policy lets in: NULL when there
 * is no such area or it is not soundd's (errno says). Kept until the
 * program ends. */
struct streams_area *mixer_attach(void);

/* Whether a sound server is running on the area. */
bool mixer_serving(const struct streams_area *a);

uint32_t mixer_master(const struct streams_area *a); /* percent */
void mixer_set_master(struct streams_area *a, uint32_t percent);

/* The 3D effect, as its place among streams_effect's names (0: none); and
 * another asked for, which soundd takes up within a period. A place there
 * is none at is not asked for. */
uint32_t mixer_effect(const struct streams_area *a);
void mixer_set_effect(struct streams_area *a, uint32_t place);

/* The programs playing now, into out[0..room): how many. */
uint32_t mixer_streams(const struct streams_area *a, struct mixer_stream *out, uint32_t room);

/* A program's own volume; nothing for a slot there is none of. */
void mixer_set_stream(struct streams_area *a, uint32_t slot, uint32_t percent);

#endif
