/* widgets — the few controls the disk tool is made of, on a canvas: a
 * button, a row of choices of which one is taken, a field of typed text, a
 * bar and a pie of coloured parts. Each control's place is a rectangle the
 * caller keeps, so that what is drawn and what a press hits are the same. */
#ifndef RIO_DISKS_WIDGETS_H
#define RIO_DISKS_WIDGETS_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"

#define WIDGETS_PARTS 9u /* a table's partitions and the gaps between and around them */

struct widgets {
    struct canvas *canvas;
    const struct canvas_font *font;
};

/* One part of a bar or a pie. */
struct widgets_part {
    uint64_t weight;
    canvas_color colour;
    bool chosen;
};

canvas_color widgets_accent(void);
canvas_color widgets_card(void);
canvas_color widgets_side(void);  /* the sidebar's ground */
canvas_color widgets_track(void); /* what a button or a pair of choices lies on */
canvas_color widgets_free(void);  /* space no partition has */
canvas_color widgets_colour(uint32_t i); /* the i-th partition's */

bool widgets_inside(struct canvas_rect r, int32_t x, int32_t y);

void widgets_text(const struct widgets *w, int32_t x, int32_t y, float px, const char *text, canvas_color ink);
void widgets_text_right(const struct widgets *w, int32_t right, int32_t y, float px, const char *text, canvas_color ink);
void widgets_text_centred(const struct widgets *w, struct canvas_rect r, float px, const char *text, canvas_color ink);

/* A button: `strong` the one that does the thing, `live` whether it can be pressed. */
void widgets_button(const struct widgets *w, struct canvas_rect r, const char *label, bool strong, bool live);

/* Two choices side by side in `r`, `second` saying which is taken; pale when not `live`. */
void widgets_pair(const struct widgets *w, struct canvas_rect r, const char *first, const char *second_label,
                  bool second, bool live);
/* Which half of a pair a press at `x` is on: true for the second. */
bool widgets_pair_second(struct canvas_rect r, int32_t x);

/* A field holding `text`, with a caret when it has the keys. */
void widgets_field(const struct widgets *w, struct canvas_rect r, const char *text, bool focused);

/* Parts side by side in `r`, each as wide as its weight is of the whole. */
void widgets_bar(const struct widgets *w, struct canvas_rect r, const struct widgets_part *parts, uint32_t n);

/* Parts as slices of a pie in the square `r`, from twelve o'clock clockwise;
 * the chosen one stands out a little. */
void widgets_pie(const struct widgets *w, struct canvas_rect r, const struct widgets_part *parts, uint32_t n);
/* The slice at a point, or `n` outside the pie. */
uint32_t widgets_pie_at(struct canvas_rect r, const struct widgets_part *parts, uint32_t n, int32_t x, int32_t y);

/* A track with a block moving along it by the time: work whose end is not known. */
void widgets_busy(const struct widgets *w, struct canvas_rect r, double seconds);

/* A drive, drawn small: `removable` a stick, otherwise a drive in a case. */
void widgets_drive(const struct widgets *w, struct canvas_rect r, bool removable, canvas_color colour);

#endif
