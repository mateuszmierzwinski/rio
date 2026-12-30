/* layout — where everything stands in the Music player's window (plan
 * E4.15) and what a pointer there means: which part it is over, the setting
 * a slider's knob stands for, the moment of a track a place on the seek bar
 * is, and how far the playlist is scrolled. Pure: the window draws by these
 * boxes and asks them about every press, so the two cannot disagree.
 *
 * The window is three sheets under the menu bar: the transport (title,
 * clock, spectrum, seek bar, buttons, volume), the equaliser (its switch,
 * the presets, the preamp and ten bands) and the playlist. */
#ifndef RIO_MUSIC_LAYOUT_H
#define RIO_MUSIC_LAYOUT_H

#include <stdint.h>

#include "canvas.h"

#define LAYOUT_W 480
#define LAYOUT_H 568
#define LAYOUT_PAD 12
#define LAYOUT_ROWS 9u     /* playlist entries shown at once */
#define LAYOUT_ROW_H 20
#define LAYOUT_SLIDERS 11u /* the preamp, then the ten bands */
#define LAYOUT_PRESETS 5u
#define LAYOUT_DB_MAX 12.0f
#define LAYOUT_VOLUME_MAX 100u

enum layout_part {
    LAYOUT_NOTHING,
    /* one of each */
    LAYOUT_TITLE,
    LAYOUT_CLOCK,
    LAYOUT_SPECTRUM,
    LAYOUT_SEEK,
    LAYOUT_PREVIOUS,
    LAYOUT_PLAY,
    LAYOUT_STOP,
    LAYOUT_NEXT,
    LAYOUT_SHUFFLE,
    LAYOUT_REPEAT,
    LAYOUT_VOLUME,
    LAYOUT_SWITCH, /* the equaliser's on and off */
    LAYOUT_NOTE,   /* a line of words at the window's foot */
    /* several, by index */
    LAYOUT_PRESET,
    LAYOUT_SLIDER, /* 0 the preamp, 1..10 the bands */
    LAYOUT_ROW,    /* a shown row of the playlist, from the top */
    LAYOUT_PARTS,
};

struct layout_hit {
    enum layout_part part;
    uint32_t index;
};

/* The box of a part; of no size for a part or an index there is none of.
 * A slider's box is its whole column, a touch anywhere in which is its. */
struct canvas_rect layout_box(enum layout_part part, uint32_t index);

/* The three sheets' boxes: 0 the transport, 1 the equaliser, 2 the playlist. */
struct canvas_rect layout_sheet(uint32_t sheet);

/* What can be pressed at (x, y): a button, a bar, a slider, a row.
 * LAYOUT_NOTHING for the texts, the spectrum and the glass between. */
struct layout_hit layout_at(int32_t x, int32_t y);

/* A slider's track inside its column: the rows its knob's middle moves over. */
struct canvas_rect layout_slider_track(uint32_t index);

/* The setting a knob at row `y` stands for: +LAYOUT_DB_MAX at the track's
 * top and above, the same below 0 at its foot and under, whole dB between. */
float layout_db_at(int32_t y);

/* The row of the knob's middle for a setting (taken into range). */
int32_t layout_knob_y(float db);

/* The volume a pointer at column `x` of the volume bar asks for, and the
 * column of the knob's middle at a volume. */
uint32_t layout_volume_at(int32_t x);
int32_t layout_volume_x(uint32_t percent);

/* The moment of a track `duration_ms` long that column `x` of the seek bar
 * is; 0 for a track of unknown length. And how many of the bar's columns
 * are filled at `position_ms`. */
int64_t layout_seek_at(int32_t x, int64_t duration_ms);
int32_t layout_seek_filled(int64_t position_ms, int64_t duration_ms);

/* The playlist's first shown entry after scrolling by `rows` (below 0: up)
 * from `top`, with `count` entries: never past the last page, never before 0. */
uint32_t layout_scroll(uint32_t top, uint32_t count, int32_t rows);

/* The first shown entry that brings entry `index` into view, moving as little as may be. */
uint32_t layout_scroll_to(uint32_t top, uint32_t count, uint32_t index);

#endif
