/* panel — what rio-vlc's two panels over the picture share (plan E4.27: the
 * equalizer and the picture's adjustments): a plate with a title and a
 * close box, a button, and text that needs no font to be laid out. Pure. */
#ifndef RIO_VLC_PANEL_H
#define RIO_VLC_PANEL_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"

#define PANEL_HEAD 30   /* the rows of a panel's title */
#define PANEL_NOT_HELD (-1)

/* What a pointer event was to a panel. */
struct panel_result {
    bool taken;   /* the panel's: the program does nothing more with it */
    bool changed; /* what the panel sets (the sound's shape, the picture's colours) changed */
};

bool panel_inside(struct canvas_rect r, int32_t x, int32_t y);

/* The close box of a panel at `at`. */
struct canvas_rect panel_close_box(struct canvas_rect at);

/* The plate (it hides what is under it, light by day and dark at night), its title and its close box. */
void panel_draw_plate(struct canvas *to, const struct canvas_font *font, struct canvas_rect at, const char *title);

/* A button with its words in the middle; `on` draws it in the accent colour. */
void panel_draw_button(struct canvas *to, const struct canvas_font *font, struct canvas_rect at, const char *label, bool on);

/* Words whose middle is at x, baseline y; nothing without a font. */
void panel_text_centred(struct canvas *to, const struct canvas_font *font, int32_t x, int32_t y, const char *text,
                        canvas_color ink);

/* Words from x, baseline y; nothing without a font. */
void panel_text(struct canvas *to, const struct canvas_font *font, int32_t x, int32_t y, const char *text, canvas_color ink);

#endif
