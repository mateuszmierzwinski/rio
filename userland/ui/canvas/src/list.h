/* list — what a program draws, said as a list (plan E2.17, its first step).
 *
 * A program of the desktop draws with a handful of calls: a fill, a fill
 * over what is there, a rounded rectangle, a triangle, words. Today each is
 * rasterised by the program's processor into its window's pixels. Said as a
 * list instead, the display server's one renderer can put them on the GPU
 * (the accelerant's draw list takes exactly these), and the program rasterises
 * nothing.
 *
 * This is the list and its reference: items of one fixed size and a pool for
 * the words, which is also how it will lie in a window's shared memory, and
 * `canvas_list_replay`, which draws a list with the canvas. A list replayed
 * is, pixel for pixel, what the calls would have drawn (list_test); the GPU's
 * picture of a list is judged against it.
 *
 * **A list is read as untrusted**: it will come from another program. An
 * item of no known kind, words outside the pool, a font that is not one of
 * the server's: skipped, and the rest drawn. */
#ifndef RIO_CANVAS_LIST_H
#define RIO_CANVAS_LIST_H

#include <stdbool.h>
#include <stdint.h>

#include "canvas.h"
#include "text.h"

enum canvas_item_kind {
    CANVAS_ITEM_FILL = 1,   /* canvas_fill */
    CANVAS_ITEM_FILL_OVER,  /* canvas_fill_over */
    CANVAS_ITEM_ROUND_RECT, /* canvas_round_rect; `value` the radius */
    CANVAS_ITEM_TRIANGLE,   /* canvas_triangle; `points` its corners */
    CANVAS_ITEM_TEXT,       /* canvas_text; `value` the font's number, rect.x and rect.y where it begins */
};

/* 56 bytes, no pointers: the same in every program. */
struct canvas_item {
    uint32_t kind;
    struct canvas_rect rect;
    canvas_color color;
    int32_t value;
    float px;                     /* text: pixels a line */
    float points[6];              /* a triangle's corners */
    uint32_t text_at, text_bytes; /* text: where its UTF-8 lies in the pool, without a terminator */
};

struct canvas_list {
    struct canvas_item *items;
    uint32_t count, room;
    char *words; /* the pool */
    uint32_t words_used, words_room;
    uint32_t dropped; /* items that found no room: a list that says less than was drawn */
};

/* An empty list over the caller's memory. */
void canvas_list_init(struct canvas_list *l, struct canvas_item *items, uint32_t room, char *words,
                      uint32_t words_room);

/* Each adds one item, or counts it dropped when the list or the pool is full. */
void canvas_list_fill(struct canvas_list *l, struct canvas_rect r, canvas_color color);
void canvas_list_fill_over(struct canvas_list *l, struct canvas_rect r, canvas_color color);
void canvas_list_round_rect(struct canvas_list *l, struct canvas_rect r, int32_t radius, canvas_color color);
void canvas_list_triangle(struct canvas_list *l, const float xy[6], canvas_color color);
void canvas_list_text(struct canvas_list *l, uint32_t font, int32_t x, int32_t y, float px, const char *utf8,
                      canvas_color color);

/* The list drawn on a canvas, in order, with the fonts the numbers name. */
void canvas_list_replay(const struct canvas_list *l, struct canvas *c, const struct canvas_font *const *fonts,
                        uint32_t font_count);

#endif
