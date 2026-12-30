/* view — the text as it stands on the page: every line in the colours its
 * language gives it (syntax.h), wrapped to the page's width or left as one
 * long row, the lines stacked, and the way between a position in the text
 * and a point on the page.
 *
 * The page is as wide as the caller says and as high as the text needs; its
 * y runs down from the first line's top. A line's rows all have one height
 * (with Markdown's preview styling a heading's are taller). Characters are
 * measured by the caller's function, so no font is needed to test it.
 *
 * It keeps, with every line of the buffer, the line's height and the
 * scanner's state before it; after a change only the lines that changed are
 * laid out again, and the lines after them while what is open before them
 * differs (a comment or a code fence opened or closed). One line at a time is held laid
 * out in full (its spans and rows): the one asked for last. Pure. */
#ifndef RIO_EDIT_VIEW_H
#define RIO_EDIT_VIEW_H

#include <stdbool.h>
#include <stdint.h>

#include "buffer.h"
#include "markdown.h"
#include "style.h"
#include "syntax.h"
#include "wrap.h"

#define VIEW_SPANS 4096u      /* a line's styled spans at most: what is past them shows unstyled */
#define VIEW_PIECE_BYTES 200u /* the longest piece: it fits a small buffer with its end */
#define VIEW_TAB_COLUMNS 4.0f /* a tab's stops, in spaces of the plain style */
#define VIEW_UNWRAPPED 1.0e30f /* the width rows are broken at when they are not: none reaches it */

/* How the page is shown. */
struct view_mode {
    float width;      /* the page's */
    bool wrap;        /* lines broken to the width; without it every line is one row, however long */
    uint8_t language; /* an enum syn_language: the colours */
    bool preview;     /* a Markdown file in faces and sizes (headings larger, strong text bold) in place of colours */
};

/* How far the pen moves over code point `cp` in a style, `next` the code
 * point after it (0: none), for kerning. */
typedef float (*view_measure)(void *ctx, struct style style, uint32_t cp, uint32_t next);

/* One line laid out. */
struct view_line {
    uint32_t index;
    const char *text; /* its bytes, without the line end */
    uint32_t n;
    struct md_line md;    /* its kind in Markdown, for the preview styling; a paragraph otherwise */
    const struct span *span;
    uint32_t spans;
    uint8_t ground;       /* the class of what no span holds (syntax.h) */
    uint32_t state_after; /* what it leaves open for the next line */
    const struct wrap_row *row;
    uint32_t rows;
    int32_t row_height, baseline;
    int32_t top; /* its first row's top on the page */
    struct wrap_text wrap;
};

struct view {
    struct buffer *text;
    view_measure measure;
    void *ctx;
    struct view_mode mode;
    bool rich; /* Markdown's preview styling is what shows: the mode asks for it and the language is Markdown */
    uint32_t *top; /* each line's top on the page, and after the last the page's height */
    uint32_t top_room;
    struct view_line now; /* the line laid out last */
    uint32_t now_revision;
    bool now_good;
    uint32_t hint;        /* the span the last style asked for was found at */
    struct span *span; /* VIEW_SPANS of them */
    struct wrap_row *row;
    uint32_t row_room;
};

/* Where a position stands on the page. */
struct view_place {
    uint32_t line, row;
    float x;
    int32_t y, height; /* its row's top and height */
};

/* A run of a row's text in one style, as it is drawn: bytes of the line. A
 * tab is a piece by itself (nothing to draw: `tab`). */
struct view_piece {
    uint32_t start, end;
    float x, width;
    struct style style;
    bool tab;
};

/* A view of `text` shown in `mode`. False with no memory. Nothing is laid
 * out until view_refresh. */
bool view_init(struct view *v, struct buffer *text, view_measure measure, void *ctx, struct view_mode mode);
void view_free(struct view *v);

/* Another width, language or way of showing: every line is laid out again
 * at the next view_refresh. */
void view_shape(struct view *v, struct view_mode mode);

/* The lines that changed laid out again. The page's rows from `*from` up to
 * `*to` are what may look different (either may be NULL); false with no
 * memory, the page then as it was. Call after every change, before anything
 * else is asked. */
bool view_refresh(struct view *v, int32_t *from, int32_t *to);

int32_t view_height(const struct view *v);

/* The line whose rows hold page row `y` (the first or last line outside the page). */
uint32_t view_line_at(const struct view *v, int32_t y);

/* Line `index` laid out; good until another line is asked for or the text changes. */
const struct view_line *view_line(struct view *v, uint32_t index);

struct view_place view_place(struct view *v, uint32_t at);

/* The position nearest the page's point: in the row there, before the
 * character whose middle is right of x. */
uint32_t view_at(struct view *v, float x, int32_t y);

/* Where the row a position stands in begins, and where a caret at its end
 * stands: before the blank the row was broken after, so that it stays in
 * the row. */
uint32_t view_row_start(struct view *v, uint32_t at);
uint32_t view_row_end(struct view *v, uint32_t at);

/* Row `row` of a laid-out line as pieces, left to right, into `piece` (at
 * most `room`): how many. */
uint32_t view_pieces(struct view *v, const struct view_line *line, uint32_t row, struct view_piece *piece, uint32_t room);

/* The same, but only the pieces that reach into the page's x `from` up to
 * `to`: what shows of a long row that is scrolled sideways. */
uint32_t view_pieces_within(struct view *v, const struct view_line *line, uint32_t row, float from, float to, struct view_piece *piece,
                            uint32_t room);

/* How wide the widest first row is among the lines that show between page
 * rows `from` and `to`: how far a page that is not wrapped scrolls sideways. */
float view_widest(struct view *v, int32_t from, int32_t to);

#endif
