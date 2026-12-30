/* label — the Music player's texts (plan E4.15): a time as a clock, what a
 * track is called, a band's name and a setting in dB. Pure. The names come
 * from files' tags and paths: any bytes become a label that fits its room
 * and holds no control character. */
#ifndef RIO_MUSIC_LABEL_H
#define RIO_MUSIC_LABEL_H

#include <stddef.h>
#include <stdint.h>

#define LABEL_CLOCK 16u /* "100:00:00" and its NUL, with room */
#define LABEL_TITLE 256u
#define LABEL_SHORT 12u /* "+12 dB", "16k" */

/* "3:07", "1:02:03" from an hour on, "--:--" for a time that is not known
 * (below 0); nothing is longer than 99:59:59. */
void label_clock(int64_t ms, char out[LABEL_CLOCK]);

/* The file's name in a path: what follows its last '/'. */
const char *label_file_name(const char *path);

/* What a track is called: "artist - title" from its tags, the title alone
 * without an artist, the file's name without either. Control characters
 * become '?'; cut to `room` between UTF-8 characters, never inside one. */
void label_title(const char *artist, const char *title, const char *path, char *out, size_t room);

/* The first `chars` characters (UTF-8's, not bytes) of `text`, and "..."
 * when it has more: for a caller fitting a label to a width, one character
 * less at a time. `room` of LABEL_TITLE + 4 holds any label's cut. */
void label_cut(const char *text, size_t chars, char *out, size_t room);

/* How many characters the text has. */
size_t label_characters(const char *text);

/* "31", "125", "1k", "16k": band `band`'s name from its centre in Hz. */
void label_band(double hz, char out[LABEL_SHORT]);

/* "+12 dB", "0 dB", "-3 dB". */
void label_db(float db, char out[LABEL_SHORT]);

#endif
