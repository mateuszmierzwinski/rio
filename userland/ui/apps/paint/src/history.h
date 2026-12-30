/* history — a picture's states one after another, to step back and forward
 * through (plan E5.2: undo and redo). Each state is the whole picture as it
 * was after a change; the last one is the picture as it is now, which is
 * also what a shape being dragged out is drawn over again and again.
 *
 * **Its memory is bounded twice**: never more than HISTORY_STATES states, and
 * never more than HISTORY_BYTES of them, whichever is fewer for the picture's
 * size (history_room). When there is no room for one more, the oldest is let
 * go. A 640 x 480 picture keeps 33 states (32 steps back, 39 MiB at the
 * most); the largest the program takes, 1024 x 768, keeps 21 (20 steps back,
 * 63 MiB). States are made as they are needed, not ahead.
 *
 * Pure: no window, no file. */
#ifndef RIO_PAINT_HISTORY_H
#define RIO_PAINT_HISTORY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "canvas.h"

#define HISTORY_STATES 33u          /* at most: the picture as it is and 32 before it */
#define HISTORY_BYTES (64u << 20)   /* of pixels kept, at most */

struct history {
    uint32_t *state[HISTORY_STATES]; /* oldest first, each width x height pixels */
    uint32_t room;                   /* states this picture's size allows */
    uint32_t count;                  /* states there are */
    uint32_t at;                     /* the one the picture shows */
    int32_t width, height;
};

/* How many states a picture of this size may keep: 2 at the least (one step back), HISTORY_STATES at the most. */
uint32_t history_room(int32_t width, int32_t height);

/* A history begun for this picture, which is its first state; whatever the
 * history held is freed (a zeroed history holds nothing). False with no
 * memory or a picture of no size: the history is then empty and every other
 * call on it does nothing. */
bool history_begin(struct history *h, const struct canvas *picture);

/* The picture as it is now kept as the newest state: what was stepped back
 * from is forgotten, and the oldest is let go when there is no room. False,
 * with nothing kept, for a picture of another size or with no memory at all. */
bool history_commit(struct history *h, const struct canvas *picture);

/* The picture made the state before, or the state after, the one it shows.
 * False, with the picture left alone, when there is none. */
bool history_undo(struct history *h, struct canvas *picture);
bool history_redo(struct history *h, struct canvas *picture);

/* The picture made the state it last showed again: what was drawn since the last commit is gone. */
bool history_restore(const struct history *h, struct canvas *picture);

bool history_can_undo(const struct history *h);
bool history_can_redo(const struct history *h);

/* Everything freed; the history is empty. */
void history_end(struct history *h);

#endif
