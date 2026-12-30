#include "fields.h"

#include <stdio.h>
#include <string.h>

#define LINE_MOST 32u  /* a line of the best-times file, at most */
#define DIGITS_MOST 5u /* FIELDS_TIME_MOST's */

static const struct fields_size sizes[FIELDS_SIZES] = {
    {"Paddock", "paddock", 10, 8, 10},
    {"Meadow", "meadow", 15, 12, 30},
    {"Outback", "outback", 24, 15, 70},
};

const struct fields_size *fields_size(uint32_t index) {
    return &sizes[index < FIELDS_SIZES ? index : 0];
}

static int32_t smaller(int32_t a, int32_t b) {
    return a < b ? a : b;
}

int32_t fields_most_mines(int32_t cols, int32_t rows) {
    if (cols <= 0 || rows <= 0) {
        return 0;
    }
    return cols * rows - smaller(cols, 3) * smaller(rows, 3);
}

bool fields_new(struct fields *f, int32_t cols, int32_t rows, int32_t mines) {
    if (cols < 1 || cols > FIELDS_COLS_MAX || rows < 1 || rows > FIELDS_ROWS_MAX) {
        return false;
    }
    if (mines < 1 || mines > fields_most_mines(cols, rows)) {
        return false;
    }
    memset(f, 0, sizeof *f);
    f->cols = cols, f->rows = rows, f->mines = mines;
    f->state = FIELDS_READY, f->struck = -1;
    return true;
}

static bool in_the_field(const struct fields *f, int32_t col, int32_t row) {
    return col >= 0 && col < f->cols && row >= 0 && row < f->rows;
}

int32_t fields_around(const struct fields *f, int32_t at, int32_t around[FIELDS_AROUND]) {
    int32_t col = at % f->cols, row = at / f->cols, n = 0;
    for (int32_t dr = -1; dr <= 1; dr++) {
        for (int32_t dc = -1; dc <= 1; dc++) {
            if ((dr != 0 || dc != 0) && in_the_field(f, col + dc, row + dr)) {
                around[n++] = (row + dr) * f->cols + col + dc;
            }
        }
    }
    return n;
}

/* Whether `at` is the cell `centre` or one of those around it. */
static bool beside(const struct fields *f, int32_t at, int32_t centre) {
    int32_t dc = at % f->cols - centre % f->cols, dr = at / f->cols - centre / f->cols;
    return dc >= -1 && dc <= 1 && dr >= -1 && dr <= 1;
}

/* The cells a mine may lie in when `first` is opened first; how many. */
static int32_t cells_away_from(const struct fields *f, int32_t first, int32_t away[FIELDS_CELLS_MAX]) {
    int32_t n = 0;
    for (int32_t at = 0; at < f->cols * f->rows; at++) {
        if (!beside(f, at, first)) {
            away[n++] = at;
        }
    }
    return n;
}

/* Every cell's count of the mines around it. */
static void count_the_mines_around(struct fields *f) {
    int32_t around[FIELDS_AROUND];
    for (int32_t at = 0; at < f->cols * f->rows; at++) {
        int32_t n = fields_around(f, at, around);
        f->cell[at].near = 0;
        for (int32_t i = 0; i < n; i++) {
            f->cell[at].near += f->cell[around[i]].mine ? 1u : 0u;
        }
    }
}

/* The mines laid at random in cells away from the first opening: each of
 * the cells that may hold one is as likely as another. */
static void lay_the_mines(struct fields *f, int32_t first, struct gamekit_random *r) {
    int32_t away[FIELDS_CELLS_MAX];
    int32_t n = cells_away_from(f, first, away);
    for (int32_t laid = 0; laid < f->mines && laid < n; laid++) {
        int32_t pick = laid + (int32_t)gamekit_random_below(r, (uint32_t)(n - laid));
        int32_t cell = away[pick];
        away[pick] = away[laid];
        f->cell[cell].mine = true;
    }
    count_the_mines_around(f);
}

/* One closed cell without a flag opened; a mine there loses the game. True
 * when it opened with no mine around it: those around it open too. */
static bool uncover(struct fields *f, int32_t at) {
    struct fields_cell *cell = &f->cell[at];
    if (cell->open || cell->flag) {
        return false;
    }
    if (cell->mine) {
        f->state = FIELDS_LOST, f->struck = at;
        return false;
    }
    cell->open = true;
    f->opened++;
    return cell->near == 0;
}

/* Cell `from` opened, and from every cell with no mine around it the cells
 * around that one. A cell waits at most once: only its own opening puts it
 * there. */
static void open_from(struct fields *f, int32_t from) {
    int32_t waiting[FIELDS_CELLS_MAX], around[FIELDS_AROUND], count = 0;
    if (uncover(f, from)) {
        waiting[count++] = from;
    }
    while (count > 0) {
        int32_t n = fields_around(f, waiting[--count], around);
        for (int32_t i = 0; i < n; i++) {
            if (uncover(f, around[i])) {
                waiting[count++] = around[i];
            }
        }
    }
}

/* The game is won once all that is left closed are the mines. */
static void see_whether_cleared(struct fields *f) {
    if (f->state == FIELDS_PLAYING && f->opened == f->cols * f->rows - f->mines) {
        f->state = FIELDS_CLEARED;
    }
}

static bool over(const struct fields *f) {
    return f->state == FIELDS_CLEARED || f->state == FIELDS_LOST;
}

void fields_open(struct fields *f, int32_t col, int32_t row, struct gamekit_random *r) {
    int32_t at = row * f->cols + col;
    if (over(f) || !in_the_field(f, col, row) || f->cell[at].flag || f->cell[at].open) {
        return;
    }
    if (f->state == FIELDS_READY) {
        lay_the_mines(f, at, r);
        f->state = FIELDS_PLAYING;
    }
    open_from(f, at);
    see_whether_cleared(f);
}

static int32_t flags_around(const struct fields *f, const int32_t *around, int32_t n) {
    int32_t flags = 0;
    for (int32_t i = 0; i < n; i++) {
        flags += f->cell[around[i]].flag ? 1 : 0;
    }
    return flags;
}

void fields_open_around(struct fields *f, int32_t col, int32_t row) {
    int32_t around[FIELDS_AROUND], at = row * f->cols + col, n;
    if (f->state != FIELDS_PLAYING || !in_the_field(f, col, row) || !f->cell[at].open || f->cell[at].near == 0) {
        return;
    }
    n = fields_around(f, at, around);
    if (flags_around(f, around, n) != (int32_t)f->cell[at].near) {
        return;
    }
    for (int32_t i = 0; i < n && f->state == FIELDS_PLAYING; i++) {
        open_from(f, around[i]);
    }
    see_whether_cleared(f);
}

void fields_flag(struct fields *f, int32_t col, int32_t row) {
    struct fields_cell *cell;
    if (over(f) || !in_the_field(f, col, row) || f->cell[row * f->cols + col].open) {
        return;
    }
    cell = &f->cell[row * f->cols + col];
    cell->flag = !cell->flag;
    f->flags += cell->flag ? 1 : -1;
}

int32_t fields_mines_left(const struct fields *f) {
    return f->mines - f->flags;
}

/* ── the best times ───────────────────────────────────────────────────── */

/* The number written in all `n` bytes at `s`: digits only, DIGITS_MOST of
 * them at most, and not 0. False for anything else. */
static bool seconds_of(const char *s, size_t n, uint32_t *seconds) {
    uint32_t value = 0;
    if (n == 0 || n > DIGITS_MOST) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
        value = value * 10u + (uint32_t)(s[i] - '0');
    }
    *seconds = value;
    return value != 0;
}

/* One line taken when it is "<key> <seconds>" of one of the sizes. */
static void take_line(const char *line, size_t n, uint32_t best[FIELDS_SIZES]) {
    for (uint32_t i = 0; i < FIELDS_SIZES; i++) {
        size_t key = strlen(sizes[i].key);
        uint32_t seconds = 0;
        if (n > key + 1u && memcmp(line, sizes[i].key, key) == 0 && line[key] == ' ' &&
            seconds_of(line + key + 1u, n - key - 1u, &seconds)) {
            best[i] = seconds;
        }
    }
}

void fields_times_parse(const char *text, size_t bytes, uint32_t best[FIELDS_SIZES]) {
    size_t start = 0;
    memset(best, 0, FIELDS_SIZES * sizeof best[0]);
    for (size_t i = 0; i <= bytes; i++) {
        if (i < bytes && text[i] != '\n') {
            continue;
        }
        if (i - start <= LINE_MOST) {
            take_line(text + start, i - start, best);
        }
        start = i + 1u;
    }
}

size_t fields_times_format(const uint32_t best[FIELDS_SIZES], char out[FIELDS_TIMES_TEXT]) {
    size_t n = 0;
    out[0] = '\0';
    for (uint32_t i = 0; i < FIELDS_SIZES; i++) {
        uint32_t seconds = best[i] > FIELDS_TIME_MOST ? FIELDS_TIME_MOST : best[i];
        if (seconds != 0) {
            n += (size_t)snprintf(out + n, FIELDS_TIMES_TEXT - n, "%s %u\n", sizes[i].key, (unsigned)seconds);
        }
    }
    return n;
}

bool fields_times_better(uint32_t best, uint32_t seconds) {
    uint32_t counted = seconds == 0 ? 1u : seconds;
    return counted <= FIELDS_TIME_MOST && (best == 0 || counted < best);
}

void fields_clock(uint32_t seconds, char out[FIELDS_CLOCK]) {
    uint32_t shown = seconds > FIELDS_TIME_MOST ? FIELDS_TIME_MOST : seconds;
    snprintf(out, FIELDS_CLOCK, "%u:%02u", (unsigned)(shown / 60u), (unsigned)(shown % 60u));
}
