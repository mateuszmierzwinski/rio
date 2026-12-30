/* fader — what a mixer's fader is without a window or a sound server: a
 * level (0..100) and where its knob stands on a track, a wheel's step, the
 * level remembered while it is muted, how many faders stand side by side in
 * a width, and a name cut to the room under one.
 *
 * Pure. Levels come from an area every playing program shares and names from
 * other programs and from USB devices: any number is a level after
 * fader_clamp, any text a label after fader_label. */
#ifndef RIO_MIXER_FADER_H
#define RIO_MIXER_FADER_H

#include <stdbool.h>
#include <stdint.h>

#define FADER_LEVEL_MAX 100u
#define FADER_WHEEL_STEP 5u  /* percent a notch */
#define FADER_PITCH_MIN 58   /* pixels from one fader to the next, at the least: "100%" and a mute button fit */
#define FADER_PITCH_MAX 96   /* and at the most: a few faders do not spread over the window */
#define FADER_LABEL_ROOM 64u /* a label and its NUL */

/* A level from any number: below 0 is 0, above FADER_LEVEL_MAX is that. */
uint32_t fader_clamp(int64_t level);

/* A fader's track in a window: the row of its top (FADER_LEVEL_MAX) and how
 * many rows down its foot (0) is. */
struct fader_track {
    int32_t top, height;
};

/* The row of the knob's middle at `level`; the top for a track of no height. */
int32_t fader_knob_y(struct fader_track t, uint32_t level);

/* The level a pointer at row `y` asks for: the nearest, FADER_LEVEL_MAX at
 * the top and above, 0 at the foot and below, 0 for a track of no height.
 * fader_level_at(t, fader_knob_y(t, level)) is `level` for a track of 100
 * rows or more. */
uint32_t fader_level_at(struct fader_track t, int32_t y);

/* The level one notch of the wheel away, kept in 0..FADER_LEVEL_MAX. */
uint32_t fader_wheel(uint32_t level, bool up);

/* A fader's mute: the sound server has none, so muting stores 0 and keeps
 * the level that was there. */
struct fader_mute {
    bool muted;
    uint32_t kept; /* the level before it was muted */
};

/* The mute pressed at `level`: the level to store. Muting keeps `level` and
 * gives 0; unmuting gives back what was kept (0 when it was muted at 0). */
uint32_t fader_mute_toggle(struct fader_mute *m, uint32_t level);

/* A level seen (set here, or by another mixer): one above 0 means the fader
 * is not muted any more, whoever raised it. */
void fader_mute_follow(struct fader_mute *m, uint32_t level);

/* `count` faders side by side from the left of `width` pixels. */
struct fader_layout {
    int32_t pitch;   /* pixels from one to the next; 0 when none is shown */
    uint32_t shown;  /* the first so many have a place */
    uint32_t hidden; /* the rest have none: the width is full at FADER_PITCH_MIN each */
};

/* Faders share the width evenly, never nearer than FADER_PITCH_MIN nor
 * farther than FADER_PITCH_MAX. More than fit: the first that fit are shown
 * at FADER_PITCH_MIN and the others counted as hidden (a mixer says how
 * many). No fader, or a width under FADER_PITCH_MIN, shows none. */
struct fader_layout fader_lay_out(uint32_t count, int32_t width);

/* `name` as a label of at most `chars` bytes (and FADER_LABEL_ROOM - 1): the
 * whole name when it fits, else its start and "..." (its start alone under
 * four bytes), cut between UTF-8 characters, never inside one. Control
 * characters become '?'. NULL is the empty label. */
void fader_label(const char *name, uint32_t chars, char out[FADER_LABEL_ROOM]);

#endif
