/* conf — what the Music player keeps between runs, as the text of
 * $HOME/.config/rio/music.conf (plan E4.15): the volume and the equaliser.
 *
 *     volume=80
 *     equaliser=on
 *     preamp=-3.0
 *     bands=6.0 4.0 2.0 0.0 0.0 0.0 0.0 0.0 0.0 0.0
 *
 * Pure: text in, text out; the player's store reads and writes the file.
 * The file is anybody's to edit: a line that says nothing known is passed
 * over, a number out of range is brought into it, what is not a number
 * leaves the setting as it was, and what the text does not say is the
 * default. */
#ifndef RIO_MUSIC_CONF_H
#define RIO_MUSIC_CONF_H

#include <stddef.h>
#include <stdint.h>

#include "equaliser.h"

#define CONF_VOLUME_MAX 100u
#define CONF_VOLUME_DEFAULT 80u
#define CONF_TEXT 512u /* more than the longest text conf_format writes */
#define CONF_LINE 256u /* a longer line says nothing */

struct conf {
    uint32_t volume; /* percent */
    struct equaliser_settings eq;
};

/* The volume at its default, the equaliser on and flat. */
void conf_default(struct conf *c);

/* What `n` bytes of the file's text say, over the defaults. */
void conf_parse(struct conf *c, const char *text, size_t n);

/* The file's text for `c` (NUL-ended in `room` bytes); the bytes it needs,
 * as snprintf counts. */
size_t conf_format(const struct conf *c, char *out, size_t room);

#endif
