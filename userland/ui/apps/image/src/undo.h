/* undo — an image editor's steps back and forward (plan E5.3: undo and redo
 * of every operation). No window, no file. Pure.
 *
 * **What a step keeps is the other state, and going back or forward
 * exchanges it with the document's**, so a step costs its memory once, not
 * twice. There are four kinds, each as small as its operation allows:
 *
 *   a region     the pixels of one rectangle of one layer (a stroke, a fill,
 *                an adjustment: the part that was touched, not the layer),
 *                with the selection too when the operation moved it;
 *   a selection  the mask alone (one byte a pixel);
 *   a look       one layer's opacity, blend mode, visibility and name;
 *   a document   every layer and the selection, for what changes the layers
 *                themselves or the picture's size (add, delete, merge, scale,
 *                turn, crop, open).
 *
 * **Its memory is bounded twice**: never more than UNDO_STEPS steps, and
 * never more than the limit given at undo_begin (the program's is UNDO_BYTES)
 * of pixels and masks in them; the oldest steps are let go to make room. A
 * single step larger than the limit, or one there is no memory for, is not
 * kept — and then nothing older is kept either, because steps only make
 * sense one after another: the keep call says false and the history is empty. */
#ifndef RIO_IMAGE_UNDO_H
#define RIO_IMAGE_UNDO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "canvas.h"
#include "layers.h"
#include "select.h"

#define UNDO_STEPS 64u
#define UNDO_BYTES ((size_t)192u << 20)

enum undo_kind { UNDO_REGION, UNDO_SELECTION, UNDO_LOOK, UNDO_DOCUMENT };

struct undo_step {
    uint32_t kind;
    uint32_t layer;             /* a region's and a look's */
    struct layer look;          /* a look step's: everything of the layer but its pixels (px is NULL) */
    struct canvas_rect area;
    uint32_t *pixels;           /* area.w x area.h */
    bool with_selection;        /* `selection` is part of the step */
    struct selection selection;
    struct document *document;  /* a document step's */
    size_t bytes;               /* what it holds */
};

struct undo {
    struct undo_step step[UNDO_STEPS]; /* oldest first */
    uint32_t count;                    /* steps there are */
    uint32_t at;                       /* steps before this one can be gone back over; from it on, forward */
    size_t bytes, limit;
};

/* An empty history that may hold `limit` bytes. Nothing is freed first. */
void undo_begin(struct undo *u, size_t limit);

/* Before a layer's pixels change: `before` is the layer as it was (`width`
 * wide), `area` the part that changes (clipped to the layer by the caller),
 * `selection` the selection as it was when the operation also changes it,
 * else NULL. An area of no size keeps nothing and is true. */
bool undo_keep_region(struct undo *u, uint32_t layer, const uint32_t *before, int32_t width, struct canvas_rect area,
                      const struct selection *selection);

/* Before the selection alone changes. */
bool undo_keep_selection(struct undo *u, const struct selection *selection);

/* Before a layer's opacity, blend mode, visibility or name changes: `before` is the layer as it was. */
bool undo_keep_look(struct undo *u, uint32_t layer, const struct layer *before);

/* Before the layers or the picture's size change: all of both is copied. */
bool undo_keep_document(struct undo *u, const struct document *d, const struct selection *selection);

/* The document and the selection made what they were before the last step,
 * or after the next one. False when there is none, or when the step does not
 * fit the document it is given (a layer or an area it has not): nothing is
 * touched then. */
bool undo_back(struct undo *u, struct document *d, struct selection *s);
bool undo_forward(struct undo *u, struct document *d, struct selection *s);

bool undo_can_back(const struct undo *u);
bool undo_can_forward(const struct undo *u);

/* The newest step forgotten: for an operation that was kept and then did not happen. */
void undo_drop_newest(struct undo *u);

/* Every step freed; the history is empty and keeps its limit. */
void undo_end(struct undo *u);

#endif
