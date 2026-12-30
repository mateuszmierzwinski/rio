/* small: the small window -extract-here and -compress show: one sheet
 * with the progress line and Cancel, the question when an archive unpacks
 * to very much, and the last words when there is something to read. When
 * the work went well and there is nothing more to say than that, the
 * window closes by itself. Without a desktop the same work runs with its
 * words on the terminal. */
#ifndef RIO_ARCHIVE_SMALL_H
#define RIO_ARCHIVE_SMALL_H

#include <stdbool.h>
#include <stddef.h>

#include "flow.h"
#include "text.h"
#include "ui.h"

/* The work to do: an archive extracted beside itself, or one made. */
struct small_job {
    const char *extract;       /* the archive to extract here, or NULL to pack */
    const char *out;           /* the archive to make */
    const char *folder;        /* the folder the things to pack are in */
    const char *const *names;  /* their names there */
    size_t count;
};

struct small_start {
    struct ui *ui;                  /* NULL: no desktop; the words go to the terminal */
    const struct canvas_font *font;
    struct flow *flow;
    const struct small_job *job;
};

/* Does the job and says how it ended: 0 done, 1 failed, 3 cancelled. */
int small_run(const struct small_start *start);

#endif
