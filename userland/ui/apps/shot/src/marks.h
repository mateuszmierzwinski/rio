/* marks: what is drawn on a screenshot, kept as a list of things and not
 * as pixels: a pen's stroke, a highlighter's, an arrow, a box, a label of
 * text. Each has its colour and thickness and lies in the picture's own
 * pixels, so the same list is drawn small in the window and at full size
 * into the file. Nothing is burnt into the picture before it is saved,
 * which is what makes taking back, erasing and moving simple.
 *
 * One mark at a time is open (being made); finishing it puts it on the
 * list. Every change to the list is a step that can be taken back and done
 * again. An erased mark stays in its place, hidden, so that a mark's number
 * never changes.
 *
 * **Everything is bounded**: MARKS_MAX marks (erased ones count), MARK_POINTS_MAX
 * points a stroke, MARK_TEXT_MAX bytes a label, MARKS_STEPS_MAX steps kept
 * to take back (the oldest are forgotten first). Pure but for the strokes'
 * memory. */
#ifndef RIO_SHOT_MARKS_H
#define RIO_SHOT_MARKS_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "geom.h"

#define MARKS_MAX 512u
#define MARK_POINTS_MAX 4096u
#define MARK_TEXT_MAX 256u /* a label's bytes, its end among them */
#define MARKS_STEPS_MAX 1024u
#define MARK_NONE (-1)
#define MARK_REACH (1 << 20) /* a coordinate further from 0 is taken as this far */

enum mark_kind { MARK_PEN = 0, MARK_HIGHLIGHT, MARK_ARROW, MARK_BOX, MARK_LABEL };

struct mark {
    enum mark_kind kind;
    canvas_color colour;
    int32_t size;            /* a line's thickness; a label's letters, in pixels a line */
    struct geom_point a, b;  /* an arrow's tail and head; a box's corners; a label's top left, and its width and height */
    struct geom_point *point; /* a stroke's points, from malloc */
    uint32_t points, room;
    char text[MARK_TEXT_MAX]; /* a label's words, UTF-8 */
    bool erased;
};

enum mark_step_kind { MARK_STEP_ADD = 0, MARK_STEP_ERASE, MARK_STEP_MOVE };

struct mark_step {
    enum mark_step_kind kind;
    int32_t index;  /* which mark */
    int32_t dx, dy; /* a move's */
};

struct marks {
    struct mark mark[MARKS_MAX];
    uint32_t count; /* the marks on the list; mark[count] is the open one */
    bool open;
    struct mark_step step[MARKS_STEPS_MAX];
    uint32_t done, steps; /* step[done .. steps) were taken back and can be done again */
    uint32_t changes;     /* goes up with every change to the list: what was drawn from it is stale */
};

void marks_init(struct marks *m);

/* Every stroke's memory given back, and the list empty again. */
void marks_free(struct marks *m);

/* A mark opened at a point. False when one is open already, the list is
 * full, or there is no memory. Steps that were taken back are forgotten. */
bool marks_begin(struct marks *m, enum mark_kind kind, canvas_color colour, int32_t size, struct geom_point at);

/* The open mark carried on to a point: a stroke gets the point (not twice
 * running, and not past MARK_POINTS_MAX), an arrow or a box its other end.
 * False when nothing changed. */
bool marks_extend(struct marks *m, struct geom_point at);

/* Text put after the open label's words. False, with the label as it was,
 * when no label is open or its MARK_TEXT_MAX bytes would not hold it. */
bool marks_type(struct marks *m, const char *utf8);

/* The open label's last character taken away, whole. False when there is none. */
bool marks_untype(struct marks *m);

/* How large the open label's words are drawn: kept with it, for pointing at it later. */
void marks_measure(struct marks *m, int32_t width, int32_t height);

/* The open mark, or NULL. */
const struct mark *marks_open(const struct marks *m);

/* The open mark put on the list. False, and it is dropped, when there is
 * nothing to it: a label with no words, an arrow or a box whose ends are
 * one point. */
bool marks_finish(struct marks *m);

/* The open mark dropped. */
void marks_abandon(struct marks *m);

/* Mark `index` hidden. False for a number that is no mark's, or one erased already. */
bool marks_erase(struct marks *m, int32_t index);

/* Mark `index` moved by (dx, dy) as it is dragged; marks_drop, when it is
 * let go, makes the whole way one step. False as marks_erase; marks_drop
 * also for a way of no length. */
bool marks_drag(struct marks *m, int32_t index, int32_t dx, int32_t dy);
bool marks_drop(struct marks *m, int32_t index, int32_t dx, int32_t dy);

/* The last step taken back, or done again. False when there is none, or a mark is open. */
bool marks_undo(struct marks *m);
bool marks_redo(struct marks *m);
bool marks_can_undo(const struct marks *m);
bool marks_can_redo(const struct marks *m);

/* The topmost mark not erased that the point touches, within `slack`
 * pixels: a stroke, an arrow and a box by their lines (a box's inside is
 * not the box), a label by its rectangle. MARK_NONE when none. */
int32_t marks_hit(const struct marks *m, struct geom_point at, int32_t slack);

/* The topmost label not erased whose rectangle holds the point, or MARK_NONE. */
int32_t marks_label_at(const struct marks *m, struct geom_point at);

#endif
