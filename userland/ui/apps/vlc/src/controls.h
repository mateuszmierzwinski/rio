/* controls — rio-vlc's bar under the picture (plan E4.14: VLC with an
 * interface in our toolkit): a line to seek along, buttons to play and
 * pause, to stop and to loop (plan E4.27), the clock, and the volume. Pure:
 * where things are, what a place on the bar means, how a film fits a
 * window, and the bar's picture. */
#ifndef RIO_VLC_CONTROLS_H
#define RIO_VLC_CONTROLS_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"

#define CONTROLS_BAR 64    /* the bar's height */
#define CONTROLS_CLOCK 24u /* room for "1:02:03 / 2:00:00" */

enum controls_part { CONTROLS_NOTHING, CONTROLS_SEEK, CONTROLS_PLAY, CONTROLS_VOLUME, CONTROLS_STOP, CONTROLS_LOOP };

struct controls {
    int32_t width;      /* the bar's width: the window's */
    int64_t length_ms;  /* the film's length; 0: not known */
    int64_t time_ms;    /* where it is */
    bool playing;
    int32_t volume;     /* 0 to 100 */
    enum controls_part lit; /* the part under the pointer */
    bool looping;       /* the film begins again when it ends: the loop button is on */
    bool over_picture;  /* the bar lies over the film (full screen): a dark ground and white words, whatever the look */
};

/* The largest picture no wider than `most_w` and no higher than `most_h`
 * with the film's proportions, both sides even and at least 2; a film with
 * no size gets most_w x most_h. `w` and `h` of the answer are the picture's. */
struct canvas_rect controls_fit(int32_t film_w, int32_t film_h, int32_t most_w, int32_t most_h);

/* What is at (x, y) of the bar. */
enum controls_part controls_at(const struct controls *c, int32_t x, int32_t y);

/* The time a press at x on the seek line asks for (0 when the length is not known). */
int64_t controls_seek_ms(const struct controls *c, int32_t x);

/* The volume a press at x on the volume line asks for, 0 to 100. */
int32_t controls_volume_at(const struct controls *c, int32_t x);

/* "m:ss" or "h:mm:ss" of a time; "m:ss / m:ss" of a time and a length that is known. */
void controls_clock(char out[CONTROLS_CLOCK], int64_t time_ms, int64_t length_ms);

/* The bar drawn into `to` with its top left at (0, top). */
void controls_draw(struct canvas *to, int32_t top, const struct canvas_font *font, const struct controls *c);

#endif
