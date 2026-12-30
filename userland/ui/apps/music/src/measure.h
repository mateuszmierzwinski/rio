/* measure — how long the playlist's files play, looked up on a thread of
 * its own (plan E4.15) so that a list of a thousand files does not hold the
 * window: the window asks about one file at a time and takes the answer
 * when it is there. */
#ifndef RIO_MUSIC_MEASURE_H
#define RIO_MUSIC_MEASURE_H

#include <stdbool.h>
#include <stdint.h>

#include "playlist.h"

/* Starts the thread; false when it could not be made (nothing is measured then). */
bool measure_start(void);

/* Asks how long `path` plays. False while the last question is not yet
 * answered and taken: one at a time. */
bool measure_ask(const char *path);

/* The answer when one is there: the path asked about and its duration in
 * ms, PLAYLIST_UNREADABLE for a file that is no music or does not say. */
bool measure_answer(char path[PLAYLIST_PATH], int64_t *duration_ms);

/* Ends the thread and waits for it. */
void measure_close(void);

#endif
