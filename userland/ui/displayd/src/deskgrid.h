/* deskgrid — where the desktop's icons stand (Matt, 2026-12-29: the desktop
 * is a folder whose icons can be moved, aligned and sorted).
 *
 * A grid of cells, columns from the left, rows from the top. Each icon is
 * known by a key (a fixed one's name, "vol:<label>", "file:<name>") and
 * keeps its cell while it is there and after it has gone (a stick pulled
 * out comes back where it was). A new one takes the first free cell, down
 * the first column and then the next.
 *
 * Pure: the keys come from launch.c, the places are kept in a file by
 * displayd. */
#ifndef DISPLAYD_DESKGRID_H
#define DISPLAYD_DESKGRID_H

#include <stdbool.h>
#include <stdint.h>

#define DESKGRID_MAX 96u /* places remembered: the icons there and the ones that went */
#define DESKGRID_KEY 80u

struct deskgrid_place {
    char key[DESKGRID_KEY];
    int16_t col, row;
    bool there; /* on the desktop now */
};

struct deskgrid {
    struct deskgrid_place place[DESKGRID_MAX];
    uint32_t n;
    int32_t cols, rows; /* the cells the screen has room for */
};

/* The grid's size; icons whose cells are now outside it are placed anew. */
void deskgrid_size(struct deskgrid *g, int32_t cols, int32_t rows);

/* The icons on the desktop now, in their own order: a known key keeps its
 * cell, a new one takes the first free cell, the others are marked gone.
 * A key that finds no room (every cell taken, or the table full) shares
 * the last cell rather than vanish. */
void deskgrid_set(struct deskgrid *g, const char *const *key, uint32_t n);

/* The cell of the icon `key`; false when it is not on the desktop. */
bool deskgrid_cell(const struct deskgrid *g, const char *key, int32_t *col, int32_t *row);

/* The icon dropped on cell (col, row): it goes there, or to the nearest free
 * cell when another stands there. True when it moved. */
bool deskgrid_move(struct deskgrid *g, const char *key, int32_t col, int32_t row);

/* The icons there packed in the order given (alignment keeps the order they
 * stand in; sorting gives another): down the first column, then the next. */
void deskgrid_pack(struct deskgrid *g, const char *const *key, uint32_t n);

/* The keys of the icons there in the order they stand (column by column,
 * each from its top): what alignment packs. How many, at most `room`. */
uint32_t deskgrid_standing(const struct deskgrid *g, const char **key, uint32_t room);

/* The places as text, a line "<col> <row> <key>" each, and read back (lines
 * that are not such are passed over). Returns the bytes written, cut to
 * whole lines that fit. */
uint32_t deskgrid_text(const struct deskgrid *g, char *out, uint32_t room);
void deskgrid_take(struct deskgrid *g, const char *text);

#endif
