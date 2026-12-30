/* fields — the rules of Quokka Fields (plan E5.9), RIO's mine-clearing
 * puzzle: a field of cells, some hiding a mine; an opened cell says how many
 * of the cells around it hide one. No drawing and no files: the board, the
 * three sizes, opening, flags, the end of the game, and the text of the
 * best-times file there and back.
 *
 * The mines are laid at the first opening, never under it nor around it, so
 * the first opening always uncovers an area. */
#ifndef RIO_FIELDS_H
#define RIO_FIELDS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gamekit.h"

#define FIELDS_COLS_MAX 30
#define FIELDS_ROWS_MAX 20
#define FIELDS_CELLS_MAX (FIELDS_COLS_MAX * FIELDS_ROWS_MAX)
#define FIELDS_SIZES 3u
#define FIELDS_AROUND 8          /* the cells around one, at most */
#define FIELDS_TIME_MOST 99999u  /* seconds: the longest time kept or shown */
#define FIELDS_CLOCK 12          /* a clock's text with its end: "1666:39" */
#define FIELDS_TIMES_TEXT 96u    /* the best-times file, with its end */

enum fields_state {
    FIELDS_READY,   /* nothing opened yet: no mine is laid */
    FIELDS_PLAYING,
    FIELDS_CLEARED, /* every cell without a mine is open */
    FIELDS_LOST,    /* a mine was opened */
};

struct fields_cell {
    bool mine, open, flag;
    uint8_t near; /* the mines around it */
};

struct fields {
    int32_t cols, rows, mines;
    enum fields_state state;
    int32_t opened; /* cells open */
    int32_t flags;  /* flags standing */
    int32_t struck; /* the mine that was opened, once lost */
    struct fields_cell cell[FIELDS_CELLS_MAX]; /* row by row */
};

/* One of the three sizes the game offers. */
struct fields_size {
    const char *name; /* for a person: "Paddock" */
    const char *key;  /* in the best-times file: "paddock" */
    int32_t cols, rows, mines;
};

/* Size `index` (below FIELDS_SIZES; anything else is the first). */
const struct fields_size *fields_size(uint32_t index);

/* The most mines a field may hide: every cell but a first opening's and
 * those around it. */
int32_t fields_most_mines(int32_t cols, int32_t rows);

/* A fresh field. False, and the field untouched, for a size outside the
 * limits or a count of mines that is none or more than fits. */
bool fields_new(struct fields *f, int32_t cols, int32_t rows, int32_t mines);

/* The cells around cell `at`, as places in `cell`; how many (3 in a
 * corner, 5 on an edge, 8 inside). */
int32_t fields_around(const struct fields *f, int32_t at, int32_t around[FIELDS_AROUND]);

/* Opens a closed cell without a flag. The first opening lays the mines
 * (from `r`) away from it. A cell with no mine around opens those around it
 * too, and so on. A mine loses the game; the last cell without one wins it.
 * Nothing happens outside the field, on a flag, or once the game is over. */
void fields_open(struct fields *f, int32_t col, int32_t row, struct gamekit_random *r);

/* On an open cell whose number of mines is matched by the flags around it:
 * opens the other cells around it (a flag in the wrong place loses). */
void fields_open_around(struct fields *f, int32_t col, int32_t row);

/* Sets or takes a closed cell's flag, while the game is not over. */
void fields_flag(struct fields *f, int32_t col, int32_t row);

/* Mines less flags: what the counter shows (below 0 with too many flags). */
int32_t fields_mines_left(const struct fields *f);

/* ── the best times ───────────────────────────────────────────────────── */

/* The file's text read: a line "<key> <seconds>" a size, seconds from 1 to
 * FIELDS_TIME_MOST in digits only. `best[i]` is size i's time, or 0 for
 * none. Whatever else the text holds (other words, signs, numbers too
 * long, lines too long, bytes of nothing) is passed over. */
void fields_times_parse(const char *text, size_t bytes, uint32_t best[FIELDS_SIZES]);

/* The file's text for these times (sizes with none left out); its length.
 * `out` holds FIELDS_TIMES_TEXT. */
size_t fields_times_format(const uint32_t best[FIELDS_SIZES], char out[FIELDS_TIMES_TEXT]);

/* Whether `seconds` is a new best over `best` (0: none yet). A time of 0
 * counts as one second. */
bool fields_times_better(uint32_t best, uint32_t seconds);

/* Seconds as "m:ss", cut at FIELDS_TIME_MOST. */
void fields_clock(uint32_t seconds, char out[FIELDS_CLOCK]);

#endif
