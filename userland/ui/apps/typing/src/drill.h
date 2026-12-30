/* drill: one text being typed. A right key moves on, a wrong key stays
 * where it is and is counted, and the place it happened at is remembered
 * so the text can show it. The count of a whole lesson (several drills) is
 * kept in a tally beside it. Time runs from a drill's first key to its
 * last; a pause is left out. Pure: the clock is handed in. */
#ifndef RIO_TYPING_DRILL_H
#define RIO_TYPING_DRILL_H

#include <stdbool.h>
#include <stdint.h>

#include "keyset.h"

#define DRILL_TEXT_MAX 512u
#define DRILL_COUNT_MOST 99999999u /* a count stops here */
#define DRILL_GAP_MOST_MS 10000    /* a longer wait between two keys counts as this much */

/* What was struck over one or more drills. */
struct tally {
    uint32_t hits, misses;
    int64_t ms;                     /* typing time, first key to last, of every drill so far */
    uint32_t struck[KEYSET_CODES];  /* right strikes, by the key wanted */
    uint32_t missed[KEYSET_CODES];  /* wrong strikes, by the key wanted */
};

struct drill {
    char text[DRILL_TEXT_MAX];
    uint32_t length, at;            /* `at`: the character wanted next */
    uint8_t slipped[DRILL_TEXT_MAX]; /* 1 where a wrong key was struck before the right one */
    bool running;                   /* the first key was struck and the last was not */
    int64_t last_ms;                /* the clock at the last key counted */
};

enum drill_step { DRILL_IGNORED, DRILL_RIGHT, DRILL_WRONG, DRILL_FINISHED };

/* The text taken (cut to what fits, and at the first character that is no
 * key), nothing typed yet. NULL is an empty text. */
void drill_begin(struct drill *d, const char *text);

/* A character struck at `now_ms`. DRILL_IGNORED for what is no key or
 * when the text is typed out; DRILL_FINISHED for the last right key. */
enum drill_step drill_type(struct drill *d, struct tally *t, char ch, int64_t now_ms);

/* The character wanted next; 0 when the text is typed out. */
char drill_wanted(const struct drill *d);

bool drill_is_done(const struct drill *d);

/* A pause ends at `now_ms`: the time it took is not typing time. */
void drill_resume(struct drill *d, int64_t now_ms);

/* The tally's time with the time since the last key, as a clock on the screen shows it. */
int64_t drill_live_ms(const struct drill *d, const struct tally *t, int64_t now_ms);

#endif
