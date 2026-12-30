/* view: the window's picture, drawn on any canvas of the window's size
 * from what the app is (app.h). Only the canvas's own calls are used:
 * fills, rounded rectangles, triangles, words, and pictures copied in.
 *
 * Two things are kept as pictures and copied, because drawing them anew
 * would cost the board too much: the field (what the turtle drew, with the
 * turtle on a copy of it) and the tutor's portrait, which is drawn again
 * only when Quill's face changes. While the turtle walks, only the part of
 * the field that changed is copied (`view_draw_field`); everything else is
 * drawn when the app says it is stale (`view_draw`). Nothing is asked of
 * the memory for a frame. */
#ifndef RIO_LOGO_VIEW_H
#define RIO_LOGO_VIEW_H

#include <stdbool.h>

#include "app.h"
#include "canvas.h"
#include "text.h"
#include "ui_menu.h"

struct view {
    const struct canvas_font *font; /* words */
    const struct canvas_font *mono; /* programs: every character as wide as the next */
    struct ui_menu *menu;           /* drawn last, over everything; NULL: no menu bar */
    struct canvas portrait;         /* Quill on the tutor panel's paper; px from malloc */
    int portrait_face;              /* the face it was drawn with, or -1 */
};

/* False with no memory for the portrait. */
bool view_begin(struct view *v, const struct canvas_font *font, const struct canvas_font *mono, struct ui_menu *menu);
void view_end(struct view *v);

/* Everything under the window's tab. The app is no longer stale after it. */
void view_draw(struct view *v, struct app *a, struct canvas *window);

/* The part of the field that changed shown again (and the turtle's
 * coordinates, when they are shown). The part of the window that changed;
 * no width when nothing did. */
struct canvas_rect view_draw_field(struct view *v, struct app *a, struct canvas *window);

#endif
