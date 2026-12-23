/* vt — see vt.h. */
#include "vt.h"

#include <string.h>

enum { GROUND, ESCAPE, CSI, OSC, OSC_ESCAPE, CHARSET };

#define ALL_ROWS(v) ((v)->rows >= 64 ? ~0ull : (1ull << (v)->rows) - 1ull)

static int32_t clamp(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static void touch(struct vt *v, int32_t y) {
    v->dirty |= 1ull << clamp(y, 0, v->rows - 1);
}

static struct vt_cell blank(const struct vt *v) {
    return (struct vt_cell){' ', v->fg, v->bg, 0};
}

/* Columns [x0, x1) of row y blanked, in the colours now set. */
static void erase(struct vt *v, int32_t y, int32_t x0, int32_t x1) {
    y = clamp(y, 0, v->rows - 1);
    for (int32_t x = clamp(x0, 0, v->cols); x < clamp(x1, 0, v->cols); x++) {
        v->cell[y][x] = blank(v);
    }
    touch(v, y);
}

/* Rows [from, to] moved up n within themselves, the freed rows blanked
 * (negative n: down). */
static void scroll(struct vt *v, int32_t from, int32_t to, int32_t n) {
    int32_t rows = to - from + 1, by = clamp(n < 0 ? -n : n, 0, rows);
    if (rows <= 0 || by == 0) {
        return;
    }
    if (n > 0) {
        memmove(v->cell[from], v->cell[from + by], (size_t)(rows - by) * sizeof v->cell[0]);
    } else {
        memmove(v->cell[from + by], v->cell[from], (size_t)(rows - by) * sizeof v->cell[0]);
    }
    for (int32_t i = 0; i < by; i++) {
        erase(v, n > 0 ? to - i : from + i, 0, v->cols);
    }
    for (int32_t y = from; y <= to; y++) {
        touch(v, y);
    }
}

static void move_to(struct vt *v, int32_t x, int32_t y) {
    touch(v, v->y);
    v->x = clamp(x, 0, v->cols - 1), v->y = clamp(y, 0, v->rows - 1);
    v->wrap_next = false;
    touch(v, v->y);
}

/* Down a row; at the region's foot the region scrolls instead. */
static void line_feed(struct vt *v) {
    if (v->y == v->bottom) {
        scroll(v, v->top, v->bottom, 1);
    } else {
        move_to(v, v->x, v->y + 1);
    }
    v->wrap_next = false;
}

static void reverse_line_feed(struct vt *v) {
    if (v->y == v->top) {
        scroll(v, v->top, v->bottom, -1);
    } else {
        move_to(v, v->x, v->y - 1);
    }
}

static void put(struct vt *v, uint8_t ch) {
    if (v->wrap_next) {
        v->x = 0;
        line_feed(v);
    }
    v->cell[v->y][v->x] = (struct vt_cell){ch, v->fg, v->bg, v->attr};
    touch(v, v->y);
    if (v->x == v->cols - 1) {
        v->wrap_next = true;
    } else {
        v->x++;
    }
}

/* A code point as the grid's one byte: Latin-1 as it is, the box-drawing
 * block as ASCII lines, anything else '?'. */
static uint8_t as_cell(uint32_t code) {
    if (code < 0x100u) {
        return (uint8_t)code;
    }
    if (code >= 0x2500u && code <= 0x257fu) {
        return code == 0x2500u || code == 0x2501u ? '-' : (code == 0x2502u || code == 0x2503u ? '|' : '+');
    }
    return '?';
}

/* A byte of text: ASCII at once, UTF-8 gathered to its code point. A broken
 * sequence shows as '?' and the byte that broke it is read afresh. */
static void text(struct vt *v, uint8_t b) {
    if (v->utf8_left != 0 && (b & 0xc0u) == 0x80u) {
        v->utf8_code = (v->utf8_code << 6) | (b & 0x3fu);
        if (--v->utf8_left == 0) {
            put(v, as_cell(v->utf8_code));
        }
        return;
    }
    if (v->utf8_left != 0) {
        v->utf8_left = 0;
        put(v, '?');
    }
    if (b < 0x80u) {
        put(v, b);
    } else if (b >= 0xc2u && b < 0xf5u) {
        v->utf8_left = b < 0xe0u ? 1u : (b < 0xf0u ? 2u : 3u);
        v->utf8_code = b & (b < 0xe0u ? 0x1fu : (b < 0xf0u ? 0x0fu : 0x07u));
    } else {
        put(v, '?');
    }
}

static void control(struct vt *v, uint8_t b) {
    switch (b) {
    case '\r': move_to(v, 0, v->y); break;
    case '\n':
    case 0x0b:
    case 0x0c: line_feed(v); break;
    case '\b': move_to(v, v->x - 1, v->y); break;
    case '\t': move_to(v, (v->x / 8 + 1) * 8, v->y); break;
    case 0x1b: v->state = ESCAPE; break;
    default: break; /* the bell and the rest: nothing */
    }
}

/* Parameter i, or `otherwise` when it was not given or given as 0. */
static int32_t arg(const struct vt *v, uint32_t i, int32_t otherwise) {
    return i < v->params && v->param[i] > 0 ? v->param[i] : otherwise;
}

/* ── colours and attributes (SGR) ──────────────────────────────────────── */

/* One of the sixteen nearest to an RGB colour: a bit a channel over half,
 * bright when any is over three quarters. */
static uint8_t nearest(int32_t r, int32_t g, int32_t b) {
    uint8_t c = (uint8_t)((r > 127 ? 1 : 0) | (g > 127 ? 2 : 0) | (b > 127 ? 4 : 0));
    return (uint8_t)(c | (r > 191 || g > 191 || b > 191 ? 8 : 0));
}

static uint8_t of_256(int32_t n) {
    if (n < 16) {
        return (uint8_t)clamp(n, 0, 15);
    }
    if (n >= 232) {
        return n < 244 ? 0 : (n < 250 ? 7 : 15);
    }
    n -= 16;
    return nearest(n / 36 * 51, n / 6 % 6 * 51, n % 6 * 51);
}

/* 38 or 48 at parameter i: ;5;n or ;2;r;g;b. The colour into *out, and how
 * many parameters it took after the 38. */
static uint32_t extended(const struct vt *v, uint32_t i, uint8_t *out) {
    if (i + 2u < v->params && v->param[i + 1u] == 5) {
        *out = of_256(v->param[i + 2u]);
        return 2u;
    }
    if (i + 4u < v->params && v->param[i + 1u] == 2) {
        *out = nearest(v->param[i + 2u], v->param[i + 3u], v->param[i + 4u]);
        return 4u;
    }
    return v->params; /* malformed: the rest is not read as attributes */
}

static void attribute(struct vt *v, int32_t p) {
    switch (p) {
    case 0: v->fg = VT_DEFAULT_FG, v->bg = VT_DEFAULT_BG, v->attr = 0; break;
    case 1: v->attr |= VT_BOLD; break;
    case 4: v->attr |= VT_UNDERLINE; break;
    case 7: v->attr |= VT_REVERSE; break;
    case 22: v->attr &= (uint8_t)~VT_BOLD; break;
    case 24: v->attr &= (uint8_t)~VT_UNDERLINE; break;
    case 27: v->attr &= (uint8_t)~VT_REVERSE; break;
    case 39: v->fg = VT_DEFAULT_FG; break;
    case 49: v->bg = VT_DEFAULT_BG; break;
    default: break;
    }
}

static void colour(struct vt *v, int32_t p) {
    if (p >= 30 && p <= 37) {
        v->fg = (uint8_t)(p - 30);
    } else if (p >= 40 && p <= 47) {
        v->bg = (uint8_t)(p - 40);
    } else if (p >= 90 && p <= 97) {
        v->fg = (uint8_t)(p - 90 + 8);
    } else if (p >= 100 && p <= 107) {
        v->bg = (uint8_t)(p - 100 + 8);
    } else {
        attribute(v, p);
    }
}

static void sgr(struct vt *v) {
    if (v->params == 0) {
        attribute(v, 0);
    }
    for (uint32_t i = 0; i < v->params; i++) {
        if (v->param[i] == 38) {
            i += extended(v, i, &v->fg);
        } else if (v->param[i] == 48) {
            i += extended(v, i, &v->bg);
        } else {
            colour(v, v->param[i]);
        }
    }
}

/* ── erasing, inserting, modes ─────────────────────────────────────────── */

static void erase_display(struct vt *v, int32_t how) {
    int32_t first = how == 0 ? v->y + 1 : 0, last = how == 1 ? v->y - 1 : v->rows - 1;
    if (how == 0) {
        erase(v, v->y, v->x, v->cols);
    } else if (how == 1) {
        erase(v, v->y, 0, v->x + 1);
    }
    for (int32_t y = first; y <= last; y++) {
        erase(v, y, 0, v->cols);
    }
}

static void erase_line(struct vt *v, int32_t how) {
    erase(v, v->y, how == 0 ? v->x : 0, how == 1 ? v->x + 1 : v->cols);
}

/* n cells opened at the cursor (n < 0: closed), the row's rest shifted. */
static void shift_cells(struct vt *v, int32_t n) {
    int32_t room = v->cols - v->x, by = clamp(n < 0 ? -n : n, 0, room);
    struct vt_cell *at = &v->cell[v->y][v->x];
    if (n > 0) {
        memmove(at + by, at, (size_t)(room - by) * sizeof *at);
        erase(v, v->y, v->x, v->x + by);
    } else {
        memmove(at, at + by, (size_t)(room - by) * sizeof *at);
        erase(v, v->y, v->cols - by, v->cols);
    }
}

/* The alternate screen on or off: the main one kept and brought back. */
static void alternate(struct vt *v, bool on) {
    if (v->alt == on) {
        return;
    }
    v->alt = on;
    if (on) {
        memcpy(v->kept, v->cell, sizeof v->kept);
        v->saved_x = v->x, v->saved_y = v->y;
        erase_display(v, 2);
    } else {
        memcpy(v->cell, v->kept, sizeof v->cell);
        move_to(v, v->saved_x, v->saved_y);
    }
    v->dirty = ALL_ROWS(v);
}

static void mode(struct vt *v, bool on) {
    for (uint32_t i = 0; v->question && i < v->params; i++) {
        if (v->param[i] == 25) {
            v->cursor_shown = on;
            touch(v, v->y);
        } else if (v->param[i] == 1049 || v->param[i] == 47 || v->param[i] == 1047) {
            alternate(v, on);
        }
    }
}

static void reply(struct vt *v, const char *text) {
    uint32_t n = (uint32_t)strlen(text);
    if (v->reply_len + n <= VT_REPLY_MAX) {
        memcpy(v->reply + v->reply_len, text, n);
        v->reply_len += n;
    }
}

/* A number as decimal digits into out (room for 11): how many. */
static uint32_t digits(int32_t n, char *out) {
    char rev[11];
    uint32_t len = 0, at = 0;
    do {
        rev[len++] = (char)('0' + n % 10);
        n /= 10;
    } while (n > 0 && len < sizeof rev);
    while (len > 0) {
        out[at++] = rev[--len];
    }
    return at;
}

/* "Where is the cursor?" (6) is answered ESC [ row ; col R; "are you well?" (5), ESC [ 0 n. */
static void report(struct vt *v) {
    char text[VT_REPLY_MAX] = "\x1b[";
    uint32_t n = 2;
    if (arg(v, 0, 0) == 5) {
        reply(v, "\x1b[0n");
        return;
    }
    if (arg(v, 0, 0) != 6) {
        return;
    }
    n += digits(v->y + 1, text + n);
    text[n++] = ';';
    n += digits(v->x + 1, text + n);
    text[n++] = 'R', text[n] = '\0';
    reply(v, text);
}

static void set_region(struct vt *v) {
    int32_t top = arg(v, 0, 1) - 1, bottom = arg(v, 1, v->rows) - 1;
    if (top >= 0 && bottom < v->rows && top < bottom) {
        v->top = top, v->bottom = bottom;
        move_to(v, 0, 0);
    }
}

/* ── a finished CSI sequence ───────────────────────────────────────────── */

static void csi_moves(struct vt *v, uint8_t final) {
    int32_t n = arg(v, 0, 1);
    switch (final) {
    case 'A': move_to(v, v->x, v->y - n); break;
    case 'B':
    case 'e': move_to(v, v->x, v->y + n); break;
    case 'C':
    case 'a': move_to(v, v->x + n, v->y); break;
    case 'D': move_to(v, v->x - n, v->y); break;
    case 'E': move_to(v, 0, v->y + n); break;
    case 'F': move_to(v, 0, v->y - n); break;
    case 'G':
    case '`': move_to(v, n - 1, v->y); break;
    case 'd': move_to(v, v->x, n - 1); break;
    case 'H':
    case 'f': move_to(v, arg(v, 1, 1) - 1, n - 1); break;
    default: break;
    }
}

static void csi_edits(struct vt *v, uint8_t final) {
    int32_t n = arg(v, 0, 1);
    switch (final) {
    case 'J': erase_display(v, arg(v, 0, 0)); break;
    case 'K': erase_line(v, arg(v, 0, 0)); break;
    case '@': shift_cells(v, n); break;
    case 'P': shift_cells(v, -n); break;
    case 'X': erase(v, v->y, v->x, v->x + n); break;
    case 'L': if (v->y >= v->top && v->y <= v->bottom) scroll(v, v->y, v->bottom, -n); break;
    case 'M': if (v->y >= v->top && v->y <= v->bottom) scroll(v, v->y, v->bottom, n); break;
    case 'S': scroll(v, v->top, v->bottom, n); break;
    case 'T': scroll(v, v->top, v->bottom, -n); break;
    default: break;
    }
}

static void csi_done(struct vt *v, uint8_t final) {
    switch (final) {
    case 'm': sgr(v); break;
    case 'h': mode(v, true); break;
    case 'l': mode(v, false); break;
    case 'n': report(v); break;
    case 'c': reply(v, "\x1b[?6c"); break; /* a VT102 */
    case 'r': set_region(v); break;
    case 's': v->saved_x = v->x, v->saved_y = v->y; break;
    case 'u': move_to(v, v->saved_x, v->saved_y); break;
    default:
        csi_moves(v, final);
        csi_edits(v, final);
        break;
    }
}

/* A byte inside ESC [ ... : digits and ';' build parameters (each capped,
 * the count capped), 0x40-0x7e ends it. */
static void csi(struct vt *v, uint8_t b) {
    if (b >= '0' && b <= '9') {
        uint32_t i = v->params == 0 ? 0 : v->params - 1u;
        v->params = v->params == 0 ? 1u : v->params;
        v->param[i] = v->param[i] > 9999 ? 9999 : v->param[i] * 10 + (b - '0');
    } else if (b == ';') {
        v->params = v->params == 0 ? 1u : v->params;
        if (v->params < VT_PARAMS) {
            v->param[v->params++] = 0;
        }
    } else if (b == '?') {
        v->question = true;
    } else if (b >= 0x40u && b <= 0x7eu) {
        v->state = GROUND;
        csi_done(v, b);
    } else if (b < 0x20u) {
        control(v, b);
    }
}

static void reset(struct vt *v) {
    vt_init(v, v->cols, v->rows);
}

static void escape(struct vt *v, uint8_t b) {
    v->state = GROUND;
    switch (b) {
    case '[':
        v->state = CSI, v->params = 0, v->question = false;
        memset(v->param, 0, sizeof v->param);
        break;
    case ']': v->state = OSC; break;
    case '(':
    case ')': v->state = CHARSET; break;
    case '7': v->saved_x = v->x, v->saved_y = v->y; break;
    case '8': move_to(v, v->saved_x, v->saved_y); break;
    case 'D': line_feed(v); break;
    case 'E': move_to(v, 0, v->y), line_feed(v); break;
    case 'M': reverse_line_feed(v); break;
    case 'c': reset(v); break;
    default: break;
    }
}

/* An operating-system command (a window title): skipped to its end, BEL or ESC \. */
static void osc(struct vt *v, uint8_t b) {
    if (b == 0x07u) {
        v->state = GROUND;
    } else if (b == 0x1bu) {
        v->state = OSC_ESCAPE;
    }
}

static void one(struct vt *v, uint8_t b) {
    switch (v->state) {
    case ESCAPE: escape(v, b); break;
    case CSI: csi(v, b); break;
    case OSC: osc(v, b); break;
    case OSC_ESCAPE: v->state = b == '\\' ? GROUND : OSC; break;
    case CHARSET: v->state = GROUND; break;
    default:
        if (b < 0x20u || b == 0x7fu) {
            control(v, b);
        } else {
            text(v, b);
        }
        break;
    }
}

void vt_init(struct vt *v, int32_t cols, int32_t rows) {
    memset(v, 0, sizeof *v);
    v->cols = clamp(cols, 2, VT_COLS_MAX), v->rows = clamp(rows, 2, VT_ROWS_MAX);
    v->bottom = v->rows - 1;
    v->fg = VT_DEFAULT_FG, v->bg = VT_DEFAULT_BG;
    v->cursor_shown = true;
    for (int32_t y = 0; y < v->rows; y++) {
        erase(v, y, 0, v->cols);
    }
    v->dirty = ALL_ROWS(v);
}

void vt_resize(struct vt *v, int32_t cols, int32_t rows) {
    int32_t old_cols = v->cols, old_rows = v->rows, drop;
    cols = clamp(cols, 2, VT_COLS_MAX), rows = clamp(rows, 2, VT_ROWS_MAX);
    drop = v->y >= rows ? v->y - rows + 1 : 0; /* rows off the top, so the cursor's stays */
    if (drop > 0) {
        memmove(&v->cell[0], &v->cell[drop], (size_t)(old_rows - drop) * sizeof v->cell[0]);
    }
    v->cols = cols, v->rows = rows;
    for (int32_t y = 0; y < rows; y++) {
        erase(v, y, y < old_rows - drop ? old_cols : 0, cols); /* what was not on the screen before */
    }
    v->y -= drop, v->x = clamp(v->x, 0, cols - 1);
    v->top = 0, v->bottom = rows - 1;
    v->wrap_next = false;
    v->dirty = ALL_ROWS(v);
}

void vt_feed(struct vt *v, const uint8_t *bytes, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        one(v, bytes[i]);
    }
}

uint64_t vt_take_dirty(struct vt *v) {
    uint64_t d = v->dirty & ALL_ROWS(v);
    v->dirty = 0;
    return d;
}

uint32_t vt_take_reply(struct vt *v, char *out, uint32_t room) {
    uint32_t n = v->reply_len < room ? v->reply_len : room;
    memcpy(out, v->reply, n);
    v->reply_len = 0;
    return n;
}
