/* stats: the tutor's arithmetic. Speed in words a minute (five characters
 * are a word), accuracy in percent, whether a lesson is passed and with how
 * many stars, a time as text. Pure. */
#ifndef RIO_TYPING_STATS_H
#define RIO_TYPING_STATS_H

#include <stdbool.h>
#include <stdint.h>

#define STATS_WPM_MOST 999u
#define STATS_PASS_ACCURACY 94u
#define STATS_STARS_MOST 3u
#define STATS_CLOCK_ROOM 12u

/* Words a minute for `hits` right characters in `ms` thousandths of a
 * second; 0 for no time or none typed, never above STATS_WPM_MOST. */
uint32_t stats_wpm(uint32_t hits, int64_t ms);

/* The share of right keys among all struck, in whole percent rounded
 * down; 0 when no key was struck. */
uint32_t stats_accuracy(uint32_t hits, uint32_t misses);

/* Whether a lesson is passed: accurate enough and at least as fast as it asks. */
bool stats_passed(uint32_t accuracy, uint32_t wpm, uint32_t wanted_wpm);

/* The stars of a result: 0 not passed, 1 passed, 2 at 97 percent and 5
 * words a minute over, 3 at 99 percent and 10 over. */
uint32_t stats_stars(uint32_t accuracy, uint32_t wpm, uint32_t wanted_wpm);

/* A time as minutes and seconds, "1:05", into `out` of STATS_CLOCK_ROOM
 * bytes; a time below 0 is 0:00, one above 99:59 is 99:59. */
void stats_clock(int64_t ms, char *out);

#endif
