/* progress: what every learner has reached, kept in one small text file of
 * the person's own, `$HOME/.config/rio/typing/progress`:
 *
 *     rio-typing-progress 1
 *     aid 1                    the keyboard and hands are shown (0: hidden)
 *     current Ada              the learner of the last run
 *     learner Ada              what follows is this learner's
 *     lesson 3 2 14            lesson 3: two stars, best 14 words a minute
 *     test 1 31                the one-minute test: best 31 words a minute
 *     key 102 340 12           the key of code 102 (f): 340 right, 12 wrong
 *
 * The file is read as untrusted. It must begin with the first line; after
 * that a line that is too long, has a word or a number out of its bounds,
 * or comes before any learner where it needs one, is left out and the rest
 * is still read. A file larger than PROGRESS_FILE_MAX is not read at all.
 * It is never followed through a link, and it is written beside itself and
 * renamed into place. */
#ifndef RIO_TYPING_PROGRESS_H
#define RIO_TYPING_PROGRESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "keyset.h"
#include "learner.h"

#define PROGRESS_LEARNERS 8u
#define PROGRESS_LESSONS 32u            /* room; the course has fewer */
#define PROGRESS_TESTS 2u               /* the one-minute and the three-minute test */
#define PROGRESS_COUNT_MOST 99999999u   /* a key's count stops here */
#define PROGRESS_WPM_MOST 999u
#define PROGRESS_STARS_MOST 3u
#define PROGRESS_LINE_MAX 63u
#define PROGRESS_FILE_MAX ((size_t)48 * 1024u)
#define PROGRESS_PATH_MAX 512u
#define PROGRESS_NONE (-1)

struct progress_learner {
    char name[LEARNER_NAME_ROOM];
    uint8_t stars[PROGRESS_LESSONS];
    uint16_t best_wpm[PROGRESS_LESSONS];
    uint16_t test_wpm[PROGRESS_TESTS];
    uint32_t hits[KEYSET_CODES], misses[KEYSET_CODES];
};

struct progress {
    uint32_t learners;
    struct progress_learner learner[PROGRESS_LEARNERS];
    uint32_t current; /* which learner types now; below `learners` when there is one */
    bool aid_hidden;  /* the keyboard and the hands are not shown */
};

/* Nobody yet, the aid shown. */
void progress_init(struct progress *p);

/* The learner of that name, or PROGRESS_NONE. */
int32_t progress_find(const struct progress *p, const char *name);

/* The learner of that name made the current one, added when new. Which;
 * PROGRESS_NONE for what is no name, or a new name when all places are taken. */
int32_t progress_use(struct progress *p, const char *name);

/* The current learner; with nobody yet, LEARNER_DEFAULT is added first. */
struct progress_learner *progress_current(struct progress *p);

/* Whether the learner may start lesson `index` (from 0): the first always, another once the one before is passed. */
bool progress_unlocked(const struct progress_learner *l, uint32_t index);

/* A lesson's result kept when it is better than what was there. */
void progress_keep_lesson(struct progress_learner *l, uint32_t index, uint32_t stars, uint32_t wpm);

/* A speed test's result kept when it is the best so far. True when it is. */
bool progress_keep_test(struct progress_learner *l, uint32_t test, uint32_t wpm);

/* Strikes added to the learner's counts a key; a count stops at PROGRESS_COUNT_MOST. */
void progress_add_keys(struct progress_learner *l, const uint32_t *struck, const uint32_t *missed);

/* `n` bytes of a file taken into `p` (emptied first). False, with `p`
 * empty, when they do not begin with the file's first line. */
bool progress_parse(struct progress *p, const char *text, size_t n);

/* The file's text for `p` into `out` with its end; its length, 0 when `room` bytes do not hold it. */
size_t progress_format(const struct progress *p, char *out, size_t room);

/* The file's path under the home directory. False, with an empty path,
 * when there is no home (it must begin with "/") or `room` is too small. */
bool progress_path(const char *home, char *path, size_t room);

/* The file at `path` read into `p`. False, with `p` empty, when it is not
 * there, is no plain file of the right size, or is not a progress file. */
bool progress_read(struct progress *p, const char *path);

/* `p` written to `path`: the directories above it made for the person
 * alone, the text written to a new file `<path>.new` (a link standing
 * there is removed, never written through), brought to the disk and
 * renamed over `path`. False when any of it failed; the file that was
 * there is then as it was. */
bool progress_write(const struct progress *p, const char *path);

#endif
