/* vt — a terminal's screen and the escape sequences that draw on it (the
 * Terminal program; Matt 2026-12-23: real programs to click through).
 *
 * What a program on the pty writes is fed in a byte at a time; the screen is
 * a grid of cells (a character, its colours, its attributes) with a cursor
 * and a scrolling region. It answers what xterm-speaking programs send: the
 * QuokkaOS shell's line editing, `top`, `less` and NanoG (cursor moves,
 * erasing, inserting and deleting, colours, the alternate screen, the
 * cursor's place when asked).
 *
 * **Every byte is a program's, and any program may be run**: a parameter of
 * any size, a sequence that never ends, a cursor sent anywhere are all
 * clamped to the screen; nothing is written outside the grid
 * (test/vt_test.c runs it on random bytes). Pure. */
#ifndef RIO_TERMINAL_VT_H
#define RIO_TERMINAL_VT_H

#include <stdbool.h>
#include <stdint.h>

#define VT_COLS_MAX 160
#define VT_ROWS_MAX 60
#define VT_PARAMS 8u
#define VT_REPLY_MAX 32u

#define VT_BOLD 1u
#define VT_REVERSE 2u
#define VT_UNDERLINE 4u
#define VT_DEFAULT_FG 16u /* colours 0-15 are the terminal's sixteen */
#define VT_DEFAULT_BG 17u

struct vt_cell {
    uint8_t ch; /* Latin-1; 0 and ' ' are blank */
    uint8_t fg, bg, attr;
};

struct vt {
    int32_t cols, rows;
    int32_t x, y;           /* the cursor */
    int32_t saved_x, saved_y;
    int32_t top, bottom;    /* the scrolling region's first and last row */
    uint8_t fg, bg, attr;
    bool wrap_next;         /* a character was put in the last column: the next one wraps */
    bool cursor_shown, alt;
    uint32_t state;
    int32_t param[VT_PARAMS];
    uint32_t params;
    bool question;          /* the sequence began ESC [ ? */
    uint32_t utf8_left, utf8_code;
    uint64_t dirty;         /* bit y: row y changed since vt_take_dirty */
    char reply[VT_REPLY_MAX];
    uint32_t reply_len;
    struct vt_cell cell[VT_ROWS_MAX][VT_COLS_MAX];
    struct vt_cell kept[VT_ROWS_MAX][VT_COLS_MAX]; /* the main screen while the alternate one shows */
};

/* A blank screen of cols x rows (clamped to 2..the maxima), the cursor home. */
void vt_init(struct vt *v, int32_t cols, int32_t rows);

/* The screen made cols x rows (clamped as vt_init's), what is on it kept:
 * when rows are lost, those above the cursor go first, so the line being
 * typed stays; new rows and columns are blank. The scroll region becomes the
 * whole screen. */
void vt_resize(struct vt *v, int32_t cols, int32_t rows);

/* What the program wrote. */
void vt_feed(struct vt *v, const uint8_t *bytes, uint32_t n);

/* The rows changed since the last call, bit y for row y; the cursor's row
 * is included when the cursor moved. */
uint64_t vt_take_dirty(struct vt *v);

/* What the terminal answers the program (its cursor's place, what it is):
 * up to `room` bytes into out, and how many; taken. */
uint32_t vt_take_reply(struct vt *v, char *out, uint32_t room);

#endif
