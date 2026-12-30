/* editor: the markup sheet with no window: which tool, colour and
 * thickness are chosen, and what the pointer and the keyboard do to the
 * marks with them. Places are the picture's own pixels (geom_to_picture
 * makes them from the window's). Pure but for the marks' memory.
 *
 * Pen, highlighter, arrow and box are drawn by pressing, moving and letting
 * go. The text tool's press on a finished label takes hold of it, to move
 * it; anywhere else it puts a caret there, and keys then write the label:
 * Return finishes it, Escape abandons it, and so does nothing typed. The
 * eraser hides the mark under the pointer while the button is down; it
 * never touches the picture. */
#ifndef RIO_SHOT_EDITOR_H
#define RIO_SHOT_EDITOR_H

#include <stdbool.h>
#include <stdint.h>

#include "marks.h"
#include "text.h"

#define EDITOR_COLOURS 6u
#define EDITOR_SIZES 3u
#define EDITOR_ERASER_SLACK 5 /* pixels of the picture around a mark that still erase it */

enum editor_tool { TOOL_PEN = 0, TOOL_HIGHLIGHT, TOOL_ARROW, TOOL_BOX, TOOL_TEXT, TOOL_ERASER, EDITOR_TOOLS };

enum editor_doing { EDITOR_IDLE = 0, EDITOR_DRAWING, EDITOR_TYPING, EDITOR_MOVING, EDITOR_ERASING };

struct editor {
    struct marks marks;
    const struct canvas_font *font; /* measures a label's words; NULL: a fixed width a byte */
    enum editor_tool tool;
    uint32_t colour, size; /* which of the palette, which of the three thicknesses */
    enum editor_doing doing;
    int32_t held;                  /* the label being moved */
    struct geom_point from, last;  /* where it was taken hold of, and where the pointer last was */
};

/* Red, the pen and the middle thickness chosen, no marks. */
void editor_init(struct editor *e, const struct canvas_font *font);
void editor_free(struct editor *e);

/* The palette: red, yellow, green, blue, black, white. Red for a number past it. */
canvas_color editor_colour(uint32_t index);

/* How thick a tool draws at thickness `size` (0 to 2), in the picture's
 * pixels; for the text tool, how high the letters are. 0 for a tool or a
 * thickness there is none of, and for the eraser. */
int32_t editor_thickness(enum editor_tool tool, uint32_t size);

/* A choice made; a label being typed is finished first. False, with
 * nothing changed, for a number past the choices. */
bool editor_choose_tool(struct editor *e, enum editor_tool tool);
bool editor_choose_colour(struct editor *e, uint32_t colour);
bool editor_choose_size(struct editor *e, uint32_t size);

/* The button going down, the pointer moving, and the button coming up, at
 * a place in the picture. True when what the sheet shows changed. */
bool editor_press(struct editor *e, struct geom_point at);
bool editor_move(struct editor *e, struct geom_point at);
bool editor_release(struct editor *e, struct geom_point at);

/* A key going down. True when a label is being typed: the key was the
 * label's, whatever it was. False otherwise, and nothing happened. */
bool editor_key(struct editor *e, uint32_t keysym);

/* Whatever is in the making brought to its end: a label being typed is
 * finished, a line being drawn is finished where it is. True when that
 * put a mark on the list. */
bool editor_settle(struct editor *e);

/* A step taken back or done again, after editor_settle. False when there was none. */
bool editor_undo(struct editor *e);
bool editor_redo(struct editor *e);

/* Every mark and every step gone; the choices stay. */
void editor_discard(struct editor *e);

#endif
