/* history — what was done to a buffer, so that it can be taken back and done
 * again (undo, redo). Every change to the editor's text goes through here.
 *
 * A step is one run of bytes put in or taken out, kept with its bytes. Steps
 * made between two history_begin calls are one group: undo takes a whole
 * group back. Typing joins the step before it while it carries on where
 * that one ended, a word and its blanks at a time, so undo takes back words
 * and not letters.
 *
 * **Its memory is bounded**: at most HISTORY_BYTES_MAX bytes of kept text
 * and HISTORY_STEPS_MAX steps. Past either, the oldest groups are forgotten
 * (they can no longer be undone). The byte bound is twice the longest
 * text, so one change is never too large to be kept. Pure. */
#ifndef RIO_EDIT_HISTORY_H
#define RIO_EDIT_HISTORY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "buffer.h"

#define HISTORY_BYTES_MAX ((size_t)2u * BUFFER_BYTES_MAX)
#define HISTORY_STEPS_MAX 16384u

struct history_step {
    char *text; /* the bytes put in or taken out */
    uint32_t at, n;
    uint32_t group;
    uint32_t serial; /* which state of the text this step leads to */
    bool inserted;
};

struct history {
    struct history_step *step;
    uint32_t done, count, room; /* steps that can be undone; those and the ones that can be done again */
    size_t bytes;               /* of text kept by the steps */
    uint32_t group;
    uint32_t serials;           /* the last serial given */
    uint32_t floor, saved;      /* the state under the oldest step, and the state last saved */
    bool typing;                /* the last step was typed: more typing may join it */
};

void history_init(struct history *h);
void history_free(struct history *h);

/* What follows is a new group. */
void history_begin(struct history *h);

/* `n` bytes put into the buffer at `at`, and remembered. `typed`: it may
 * join the typed step before it. False when the buffer refused (nothing
 * changed). When the step cannot be remembered for want of memory the
 * change stays and everything before it is forgotten. */
bool history_insert(struct history *h, struct buffer *b, uint32_t at, const char *text, uint32_t n, bool typed);

/* The `n` bytes at `at` taken out of the buffer, and remembered. */
void history_delete(struct history *h, struct buffer *b, uint32_t at, uint32_t n);

/* The last group taken back, or the next one done again; `*caret` where the
 * change ended. False when there is none. */
bool history_undo(struct history *h, struct buffer *b, uint32_t *caret);
bool history_redo(struct history *h, struct buffer *b, uint32_t *caret);

/* The text as it is now is what the file holds; whether it has changed since. */
void history_saved(struct history *h);
bool history_modified(const struct history *h);

#endif
