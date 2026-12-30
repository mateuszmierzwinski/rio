/* tracks — a film's audio or subtitle tracks as rio-vlc's menus list them
 * (plan E4.27): VLC's number and VLC's own description of each, copied (the
 * engine's list is given back to it at once). Pure. */
#ifndef RIO_VLC_TRACKS_H
#define RIO_VLC_TRACKS_H

#include <stdbool.h>
#include <stdint.h>

#define TRACKS_MAX 12u  /* the tracks a menu lists; a film's further ones are left out */
#define TRACKS_NAME 48u /* a description's room, its end included; longer ones are cut */
#define TRACKS_NONE INT32_MIN

struct tracks {
    uint32_t count;
    int32_t id[TRACKS_MAX];
    char name[TRACKS_MAX][TRACKS_NAME];
};

void tracks_clear(struct tracks *t);

/* One more track; a NULL or empty description becomes "Track <id>". False, and nothing added, when the list is full. */
bool tracks_add(struct tracks *t, int32_t id, const char *name);

/* VLC's number of the track at `index` of the list, or TRACKS_NONE. */
int32_t tracks_id_at(const struct tracks *t, uint32_t index);

#endif
