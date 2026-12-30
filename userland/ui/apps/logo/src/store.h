/* store: the child's programs and pictures on the disk. Programs are plain
 * text under $HOME/Documents/Logo: `name.logo` in classic Logo, `name.clogo`
 * in the C-like style, so a file says by its name which style it is in.
 *
 * Read: a plain file of at most LOGO_TEXT_MAX bytes with no NUL byte in it;
 * anything else is refused with a reason.
 *
 * Written: never over a file that is there unless the caller says the
 * person agreed (`replace`), never through a symbolic link (a link under
 * the name is refused, not followed), and always to a new file beside the
 * name first, renamed into place when it is whole. */
#ifndef RIO_LOGO_STORE_H
#define RIO_LOGO_STORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "program.h"

#define STORE_PATH 1024u
#define STORE_NAME_MAX 100u

enum store_result {
    STORE_OK,
    STORE_MISSING,   /* there is no such file */
    STORE_NOT_PLAIN, /* a folder, a device */
    STORE_TOO_LARGE,
    STORE_NOT_TEXT,  /* a NUL byte in it */
    STORE_EXISTS,    /* there is a file of that name, and nobody agreed to replace it */
    STORE_IS_LINK,   /* the name is a symbolic link: not written through */
    STORE_BAD_NAME,
    STORE_FAILED,    /* the system refused: errno says why */
    STORE_RESULTS
};

/* The folder programs are kept in, under `home`, made when it is missing. False when it cannot be had. */
bool store_folder(const char *home, char *folder, size_t room);

/* Whether a file may have this name: not empty, not too long, no '/', no
 * control character, not beginning with a dot (so never "." or ".."). */
bool store_name_ok(const char *name);

/* Whether the whole path may be written to: absolute, no ".." part, and a last part that is a good name. */
bool store_path_ok(const char *path);

/* The style a file's name says: `.clogo` the C-like one, anything else classic. */
enum logo_style store_style_of(const char *path);

/* The ending a style's programs have, with its dot. */
const char *store_suffix(enum logo_style style);

/* `suffix` put after a path that does not end in it (any case). False when `room` does not hold it. */
bool store_add_suffix(char *path, size_t room, const char *suffix);

/* A program's text into `text` (`room` bytes, ended), its length into `*n`. */
enum store_result store_read(const char *path, char *text, size_t room, uint32_t *n);

/* `n` bytes written as the file `path`. */
enum store_result store_write(const char *path, const void *bytes, size_t n, bool replace);

/* Why, for the person: the end of a sentence that begins "Not opened: " or "Not saved: ". */
const char *store_said(enum store_result r);

#endif
