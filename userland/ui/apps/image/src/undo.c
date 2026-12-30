/* undo — see undo.h. */
#include "undo.h"

#include <stdlib.h>
#include <string.h>

void undo_begin(struct undo *u, size_t limit) {
    memset(u, 0, sizeof *u);
    u->limit = limit;
}

/* What a step holds, in bytes of pixels and masks. */
static size_t weight(const struct undo_step *step) {
    size_t bytes = (size_t)step->area.w * (size_t)step->area.h * sizeof(uint32_t);
    if (step->with_selection) {
        bytes += (size_t)step->selection.width * (size_t)step->selection.height;
    }
    if (step->document != NULL) {
        bytes += doc_pixels(step->document) * step->document->count * sizeof(uint32_t);
    }
    return bytes;
}

static void free_step(struct undo_step *step) {
    free(step->pixels);
    select_end(&step->selection);
    if (step->document != NULL) {
        doc_end(step->document);
    }
    free(step->document);
    memset(step, 0, sizeof *step);
}

/* The steps from `from` on freed and forgotten. */
static void forget_from(struct undo *u, uint32_t from) {
    for (uint32_t i = from; i < u->count; i++) {
        u->bytes -= u->step[i].bytes;
        free_step(&u->step[i]);
    }
    u->count = from < u->count ? from : u->count;
    u->at = u->at < u->count ? u->at : u->count;
}

void undo_end(struct undo *u) {
    forget_from(u, 0);
}

void undo_drop_newest(struct undo *u) {
    if (u->count != 0) {
        forget_from(u, u->count - 1u);
    }
}

static void forget_oldest(struct undo *u) {
    u->bytes -= u->step[0].bytes;
    free_step(&u->step[0]);
    memmove(&u->step[0], &u->step[1], (u->count - 1u) * sizeof u->step[0]);
    u->count--, u->at--;
    memset(&u->step[u->count], 0, sizeof u->step[0]);
}

/* A step that was made whole (`made`) becomes the newest: what could have
 * been gone forward to is forgotten, and the oldest are let go for room.
 * One that was not made, or is larger than the limit, empties the history. */
static bool keep(struct undo *u, struct undo_step *step, bool made) {
    step->bytes = weight(step);
    if (!made || step->bytes > u->limit) {
        free_step(step);
        undo_end(u);
        return false;
    }
    forget_from(u, u->at);
    while (u->count == UNDO_STEPS || (u->count != 0 && u->bytes + step->bytes > u->limit)) {
        forget_oldest(u);
    }
    u->step[u->count++] = *step;
    u->at = u->count, u->bytes += step->bytes;
    return true;
}

/* The selection copied into a step when there is one to keep. False with no memory. */
static bool hold_selection(struct undo_step *step, const struct selection *selection) {
    step->with_selection = selection != NULL && select_copy(&step->selection, selection);
    return selection == NULL || step->with_selection;
}

/* The rows of `area` copied out of a layer `width` wide. NULL with no memory. */
static uint32_t *rows_of(const uint32_t *px, int32_t width, struct canvas_rect area) {
    uint32_t *rows = malloc((size_t)area.w * (size_t)area.h * sizeof *rows);
    for (int32_t y = 0; rows != NULL && y < area.h; y++) {
        memcpy(rows + (size_t)y * (size_t)area.w, px + (size_t)(area.y + y) * (size_t)width + (size_t)area.x,
               (size_t)area.w * sizeof *rows);
    }
    return rows;
}

bool undo_keep_region(struct undo *u, uint32_t layer, const uint32_t *before, int32_t width, struct canvas_rect area,
                      const struct selection *selection) {
    struct undo_step step = {.kind = UNDO_REGION, .layer = layer, .area = area};
    if (area.w <= 0 || area.h <= 0) {
        return selection == NULL || undo_keep_selection(u, selection);
    }
    step.pixels = rows_of(before, width, area);
    return keep(u, &step, hold_selection(&step, selection) && step.pixels != NULL);
}

bool undo_keep_selection(struct undo *u, const struct selection *selection) {
    struct undo_step step = {.kind = UNDO_SELECTION};
    return keep(u, &step, hold_selection(&step, selection));
}

bool undo_keep_look(struct undo *u, uint32_t layer, const struct layer *before) {
    struct undo_step step = {.kind = UNDO_LOOK, .layer = layer, .look = *before};
    step.look.px = NULL;
    return keep(u, &step, true);
}

bool undo_keep_document(struct undo *u, const struct document *d, const struct selection *selection) {
    struct undo_step step = {.kind = UNDO_DOCUMENT, .document = calloc(1, sizeof(struct document))};
    bool made = step.document != NULL && doc_copy(step.document, d);
    return keep(u, &step, made && hold_selection(&step, selection));
}

/* Whether a step can be exchanged with this document and selection without touching anything that is not theirs. */
static bool fits(const struct undo_step *step, const struct document *d, const struct selection *s) {
    struct canvas_rect inside = doc_clip(d->width, d->height, step->area);
    if (step->kind == UNDO_DOCUMENT) {
        return step->document != NULL;
    }
    if (step->with_selection && (step->selection.width != s->width || step->selection.height != s->height)) {
        return false;
    }
    return step->kind == UNDO_SELECTION ||
           (step->layer < d->count && inside.w == step->area.w && inside.h == step->area.h);
}

/* A region's kept pixels and the layer's own change places. */
static void exchange_pixels(struct undo_step *step, struct document *d) {
    uint32_t *layer = d->layer[step->layer].px;
    for (int32_t y = 0; y < step->area.h; y++) {
        uint32_t *kept = step->pixels + (size_t)y * (size_t)step->area.w;
        uint32_t *live = layer + (size_t)(step->area.y + y) * (size_t)d->width + (size_t)step->area.x;
        for (int32_t x = 0; x < step->area.w; x++) {
            uint32_t held = kept[x];
            kept[x] = live[x], live[x] = held;
        }
    }
}

/* A look step's layer and the document's change everything but their pixels. */
static void exchange_look(struct undo_step *step, struct document *d) {
    struct layer *live = &d->layer[step->layer], held = *live;
    *live = step->look, live->px = held.px;
    step->look = held, step->look.px = NULL;
}

/* What the step keeps and what the document has change places; the step's weight is counted again. */
static void exchange(struct undo *u, struct undo_step *step, struct document *d, struct selection *s) {
    if (step->kind == UNDO_REGION) {
        exchange_pixels(step, d);
    }
    if (step->kind == UNDO_LOOK) {
        exchange_look(step, d);
    }
    if (step->kind == UNDO_DOCUMENT) {
        struct document held = *d;
        *d = *step->document, *step->document = held;
    }
    if (step->with_selection) {
        struct selection held = *s;
        *s = step->selection, step->selection = held;
    }
    u->bytes -= step->bytes;
    step->bytes = weight(step);
    u->bytes += step->bytes;
}

bool undo_can_back(const struct undo *u) {
    return u->at > 0;
}

bool undo_can_forward(const struct undo *u) {
    return u->at < u->count;
}

bool undo_back(struct undo *u, struct document *d, struct selection *s) {
    if (!undo_can_back(u) || !fits(&u->step[u->at - 1u], d, s)) {
        return false;
    }
    u->at--;
    exchange(u, &u->step[u->at], d, s);
    return true;
}

bool undo_forward(struct undo *u, struct document *d, struct selection *s) {
    if (!undo_can_forward(u) || !fits(&u->step[u->at], d, s)) {
        return false;
    }
    exchange(u, &u->step[u->at], d, s);
    u->at++;
    return true;
}
