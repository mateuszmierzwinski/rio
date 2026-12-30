/* progress: the stars a child earned, lesson by lesson, kept in
 * $HOME/.config/rio/logo/progress as a few lines of text:
 *
 *     rio-logo stars 1
 *     0 3
 *     4 2
 *
 * (lesson number, stars). The file is anybody's to have written: at most
 * PROGRESS_BYTES of it are read, from a plain file only, a line that is not
 * exactly two small numbers is passed over, and no number in it is trusted
 * past its bound. It is written beside itself and renamed into place, never
 * through a link. */
#ifndef RIO_LOGO_PROGRESS_H
#define RIO_LOGO_PROGRESS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "lessons.h"

#define PROGRESS_BYTES 1024u
#define PROGRESS_STARS 3u
#define PROGRESS_PATH 512u

struct progress {
    uint8_t stars[LESSONS_MAX]; /* 0: not solved yet */
};

/* The file's path under `home` into `path`. False when there is no home or it does not fit. */
bool progress_path(const char *home, char *path, size_t room);

/* The stars a file's text says, into `*p` (all zero first). Whatever is not a line of this format is passed over. */
void progress_parse(struct progress *p, const char *text, size_t n);

/* The stars as the file's text into `out`, with its end; how many bytes. 0 when `room` is too small. */
size_t progress_format(const struct progress *p, char *out, size_t room);

/* A lesson solved with so many stars: kept when it is more than before. Whether anything changed. */
bool progress_earn(struct progress *p, uint32_t lesson, uint32_t stars);

/* How many stars in all. */
uint32_t progress_total(const struct progress *p);

/* The file read. False (and no stars) when there is none or it is no plain file. */
bool progress_load(const char *path, struct progress *p);

/* The file written, its folders made when they are missing. False with errno when it could not be. */
bool progress_save(const char *path, const struct progress *p);

#endif
