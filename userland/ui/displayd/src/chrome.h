/* chrome — a window's frame, drawn by the server into its surface (plan E4.3:
 * server-side decorations, so every window looks alike and a hung program can
 * still be moved). The title bar is left clear for the glass to show through,
 * with a sheen; the content area is a light veil over the glass. */
#ifndef DISPLAYD_CHROME_H
#define DISPLAYD_CHROME_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "scene.h"
#include "text.h"

#define CHROME_TITLE_HEIGHT 36

/* The frame into a surface of its window's size, with its title centred in the
 * title bar (font NULL: the accent's bar instead, as before there was text). */
void chrome_draw(struct canvas *surface, canvas_color accent, int32_t radius, const struct canvas_font *font,
                 const char *title);

/* The server's frame for a program's window, into its frame layer: the title
 * bar's sheen, the title and the buttons, and the rim; clear everywhere else,
 * so the program's pixels show. */
void chrome_frame(struct canvas *frame, int32_t radius, const struct canvas_font *font, const char *title);

/* A framed window's frame layer drawn again (its title changed, or its size),
 * and the scene told: nothing for a window with no frame layer. */
void chrome_refresh(struct scene *s, uint32_t id, const struct canvas_font *font, const char *title);

/* Whether (x, y), in a framed window's own coordinates, is on its close
 * button (the first of the title bar's three). */
bool chrome_on_close(int32_t x, int32_t y);

/* The content area of a surface: below the title bar, inside a margin. */
struct canvas_rect chrome_content(const struct canvas *surface);

#endif
