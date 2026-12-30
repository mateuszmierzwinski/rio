/* player — the Music player's sound (plan E4.15): one file at a time,
 * decoded by the system's FFmpeg on a thread of its own, through the
 * equaliser, into a stream of the sound server.
 *
 * The window's thread calls everything here; none of it waits for the
 * decoder but player_play and player_stop, which wait for the thread of the
 * track before to end (it looks every 5 ms). What the equaliser is set to
 * is heard after what is already on its way: at most PLAYER_CUSHION frames
 * in the server's ring and one PLAYER_CHUNK being written, about a tenth of
 * a second, and the server's own periods to the device after that. */
#ifndef RIO_MUSIC_PLAYER_H
#define RIO_MUSIC_PLAYER_H

#include <stdbool.h>
#include <stdint.h>

#include "equaliser.h"
#include "label.h"

#define PLAYER_CUSHION 4096u /* frames kept ahead in the server's ring (of its 8192): 85 ms at 48 kHz, 93 at 44.1 */
#define PLAYER_CHUNK 1024u   /* frames through the equaliser and to the server at a time */
#define PLAYER_PROBLEM 96u
#define PLAYER_BANDS 32u     /* the spectrum's bars: the Sound Recorder's wave_spectrum, compiled in as it is */

enum player_state { PLAYER_STOPPED, PLAYER_PLAYING, PLAYER_PAUSED };

/* What plays now, as the window shows it. */
struct player_now {
    enum player_state state;
    bool ended;  /* the track played to its end by itself (the window goes on to the next) */
    bool failed; /* it could not be played: `problem` says why */
    int64_t position_ms, duration_ms; /* the moment heard; -1 for a length the file does not say */
    char title[LABEL_TITLE];
    char problem[PLAYER_PROBLEM];
};

/* The settings the first track starts with. */
void player_init(const struct equaliser_settings *set, uint32_t volume_percent);

/* Whatever plays is stopped and the file at `path` played from its start. */
void player_play(const char *path);

/* Stopped: the thread ended and waited for, the stream closed and what it held dropped. */
void player_stop(void);

void player_pause(bool paused);

/* Asks for the moment `ms` of the track; heard when the decoder gets there. */
void player_seek(int64_t ms);

/* The stream's own volume, 0..100 (the sound server's gain for this program alone). */
void player_set_volume(uint32_t percent);

/* The equaliser's settings, taken before the next chunk. */
void player_set_equaliser(const struct equaliser_settings *set);

void player_now(struct player_now *now);

/* The spectrum of the moment heard (wave_spectrum); false when nothing plays or too little has. */
bool player_spectrum(float bands[PLAYER_BANDS]);

#endif
