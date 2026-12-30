/* scorefile — a game's best score, kept as one line of digits in a file of
 * the player's (`$HOME/.config/rio/games/<game>.score`).
 *
 * The file is read as untrusted: anything that is not a number of at most
 * nine digits, alone on its line, is no score, and the best is then 0. It is
 * written beside itself and renamed into place, so a reader sees the old
 * score or the new one and never half of either. */
#ifndef RIO_GAMES_SCOREFILE_H
#define RIO_GAMES_SCOREFILE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SCOREFILE_MOST 999999999u /* nine digits: the highest score kept */
#define SCOREFILE_TEXT 16u        /* room for a score's text: nine digits, a newline, the end */
#define SCOREFILE_PATH 256u       /* room for a score file's path */

/* The score that `length` bytes of a file say: digits (at most nine), then
 * nothing or one newline. 0 for anything else: an empty file, other
 * characters, a sign, more digits, more lines. */
uint32_t scorefile_parse(const char *text, size_t length);

/* A score as the file's text, in `text` of SCOREFILE_TEXT bytes; a score
 * above SCOREFILE_MOST is written as SCOREFILE_MOST. The text's length. */
size_t scorefile_format(uint32_t score, char *text);

/* The path of `game`'s score file under the home directory `home`. False,
 * with an empty path, when there is no home, the game's name is not plain
 * lower-case letters and digits, or the path would not fit `room` bytes. */
bool scorefile_path(const char *home, const char *game, char *path, size_t room);

/* The score in the file at `path`; 0 when it is not there, cannot be read,
 * is longer than a score's text, or says no score. */
uint32_t scorefile_read(const char *path);

/* The score written to `path`: the directories above it made when they are
 * not there (for the player alone), the text written to `<path>.new`,
 * brought to the disk, and renamed over `path`. False when any of it failed;
 * the file that was there is then as it was. */
bool scorefile_write(const char *path, uint32_t score);

#endif
