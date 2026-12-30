/* shotname: where a screenshot is kept and what it is called, with no
 * disk: $HOME/Pictures/Screenshots/Screenshot YYYY-MM-DD at HH.MM.SS.png,
 * and " (2)", " (3)" before the ".png" for a second and third of one
 * second. Pure. */
#ifndef RIO_SHOT_NAME_H
#define RIO_SHOT_NAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#define SHOT_PATH_MAX 512
#define SHOT_HOME_DEFAULT "/root"
#define SHOT_NUMBER_MAX 999u /* the last " (n)" tried */

/* "<home>/Pictures", the folder that is made first. A home that is NULL,
 * empty or not a path from the root is SHOT_HOME_DEFAULT. False, with `out`
 * an empty text, when `room` bytes do not hold it. */
bool shot_pictures_folder(const char *home, char *out, size_t room);

/* "<home>/Pictures/Screenshots", the same way. */
bool shot_folder(const char *home, char *out, size_t room);

/* The file's name for a moment of local time: number 1 plain, 2 and up
 * with " (n)". False, with `out` an empty text, for a time that is no
 * calendar time (a month of 13, a year before 1970 or past 9999), a number
 * of 0 or past SHOT_NUMBER_MAX, or too little room. */
bool shot_name(const struct tm *when, uint32_t number, char *out, size_t room);

/* The folder and the name as one path. False as either of them. */
bool shot_path(const char *folder, const struct tm *when, uint32_t number, char *out, size_t room);

#endif
