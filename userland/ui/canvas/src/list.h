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
    CANVAS_ITEM_TEXT,       /* canvas_text; `value` the font's number, rect.x and rect.y where it begins;
                             * rect.w above 0: canvas_text_pitched, each character that many pixels after the last */
    CANVAS_ITEM_PIXELS,     /* `rect` of the window is its own pixels, none see-through, as the program drew them
                             * there (a picture copied in): the one thing a saying program still rasterises */
};

/* 80 bytes, no pointers: the same in every program. */
struct canvas_item {
    uint32_t kind;
    struct canvas_rect clip; /* drawn inside this only; of no size: not cut */
    struct canvas_rect rect;
    canvas_color color;
    int32_t value;
    float px;                     /* text: pixels a line */
    float points[6];              /* a triangle's corners */
    uint32_t text_at, text_bytes; /* text: where its UTF-8 lies in the pool, without a terminator */
};

_Static_assert(sizeof(struct canvas_item) == 80u, "an item's layout: programs and the display server share it");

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
void canvas_list_pixels(struct canvas_list *l, struct canvas_rect r);

/* Whether any item of the list is the window's own pixels: whoever draws the
 * list then needs the window's picture as well. */
bool canvas_list_has_pixels(const struct canvas_list *l);
void canvas_list_text(struct canvas_list *l, uint32_t font, int32_t x, int32_t y, float px, const char *utf8,
                      canvas_color color);
void canvas_list_text_pitched(struct canvas_list *l, uint32_t font, int32_t x, int32_t y, float px, int32_t pitch,
                              const char *utf8, canvas_color color);

/* **A program that draws as before says its list as it goes.** From this
 * call on, whatever the canvas's own calls draw into `window`'s pixels, or
 * into any part of them (a canvas made over some rectangle of the window:
 * where it lies is told from its first pixel), is also added to `l`: placed
 * where it lies in the window and cut to the canvas it was drawn on. Drawing
 * elsewhere says nothing. One window at a time; NULL for `l` ends it. A font
 * says which of the system's it is by its `number` (text.h). */
void canvas_saying(struct canvas_list *l, const struct canvas *window);

/* **Said and not drawn**: while this is on, what is drawn into the window
 * being said is only said; its pixels are left as they are, and the
 * program rasterises nothing. For a program whose display server draws its
 * window from the list. Off again with `false`, and when the saying ends. */
void canvas_saying_only(bool only);

/* For the canvas's drawing calls: what was drawn on `c` said, if `c` lies
 * in the window that is being said. True when that is all there is to do
 * (canvas_saying_only): the call then draws nothing. A call that draws with
 * other calls stops them saying their own (`canvas_say_hush`, +1 before and
 * -1 after). */
bool canvas_say_fill(const struct canvas *c, struct canvas_rect r, canvas_color color);

/* For a drawing call a list has no item for (a picture copied or scaled in,
 * a blur, a shadow): if `c` lies in the window being said, the list counts
 * one more dropped, so that what was said is not taken for the whole of the
 * window. True when the saying is said only: the call then draws nothing,
 * and the program's redraw is made again with pixels (ui_draw_end). */
bool canvas_say_cannot(const struct canvas *c);

/* For a call that puts pixels with nothing see-through into `r` of `c` (a
 * picture copied in): said as the window's own pixels there, if `c` lies in
 * the window being said. The call draws them whatever the saying is. */
void canvas_say_pixels(const struct canvas *c, struct canvas_rect r);
bool canvas_say_fill_over(const struct canvas *c, struct canvas_rect r, canvas_color color);
bool canvas_say_round_rect(const struct canvas *c, struct canvas_rect r, int32_t radius, canvas_color color);
bool canvas_say_triangle(const struct canvas *c, const float xy[6], canvas_color color);
bool canvas_say_text(const struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px,
                     const char *utf8, canvas_color color);
bool canvas_say_text_pitched(const struct canvas *c, const struct canvas_font *f, int32_t x, int32_t y, float px,
                             int32_t pitch, const char *utf8, canvas_color color);
void canvas_say_hush(int by);

/* The list drawn on a canvas, in order, with the fonts the numbers name.
 * Where an item says "the window's own pixels", what the canvas held there
 * before the replay is put back at that item's turn: replayed into the
 * window it was said for, the pictures its program drew stay. */
void canvas_list_replay(const struct canvas_list *l, struct canvas *c, const struct canvas_font *const *fonts,
                        uint32_t font_count);

#endif
