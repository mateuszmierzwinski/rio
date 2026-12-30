/* volsheet — the small sheet the panel's sound icon opens (Matt, 2026-12-30,
 * plan P1.10: "When clicked it shows small popup to adjust master volume and
 * below clickable label 'Click to change audio settings' where on click it
 * opens system settings on sound details").
 *
 * Pure: where the sheet goes, what a place in it means, what a place on its
 * slider says the volume is, and its picture. Who opens it and what the
 * volume really is belong to displayd. */
#ifndef DISPLAYD_VOLSHEET_H
#define DISPLAYD_VOLSHEET_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"

#define VOLSHEET_WIDTH 236
#define VOLSHEET_HEIGHT 96
#define VOLSHEET_LINK "Click to change audio settings"

enum volsheet_part { VOLSHEET_NOTHING, VOLSHEET_SLIDER, VOLSHEET_LINK_ROW };

/* Where the sheet opens: above the panel's foot, its right edge with the
 * panel's, and kept on a screen of `screen` (a panel at the left edge gets
 * the sheet beside it, not off the screen). */
struct canvas_rect volsheet_place(struct canvas_rect panel_at, struct canvas_rect screen);

/* What the place (x, y), counted from the sheet's corner, is. The slider's
 * row answers for its whole height and a little beyond its ends, so a drag
 * need not be exact. */
enum volsheet_part volsheet_part_at(int32_t x, int32_t y);

/* The volume, 0 to 100, that a place x on the slider's row says: its ends
 * and anything beyond them are 0 and 100. */
uint32_t volsheet_percent_at(int32_t x);

/* The sheet's picture into `surface` (VOLSHEET_WIDTH x VOLSHEET_HEIGHT):
 * "Volume" and the percent, the slider with its knob at `percent` (more than
 * 100 is drawn as 100), and the link, picked out when `link_lit`. A NULL
 * font draws no words. */
void volsheet_draw(struct canvas *surface, const struct canvas_font *font, uint32_t percent, bool link_lit);

#endif
