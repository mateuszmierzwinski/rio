#include "deskgrid.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct deskgrid_place *find(struct deskgrid *g, const char *key) {
    for (uint32_t i = 0; i < g->n; i++) {
        if (strcmp(g->place[i].key, key) == 0) {
            return &g->place[i];
        }
    }
    return NULL;
}

static bool inside(const struct deskgrid *g, int32_t col, int32_t row) {
    return col >= 0 && row >= 0 && col < g->cols && row < g->rows;
}

/* Whether an icon that is there, other than `but`, stands on the cell. */
static bool taken(const struct deskgrid *g, int32_t col, int32_t row, const struct deskgrid_place *but) {
    for (uint32_t i = 0; i < g->n; i++) {
        const struct deskgrid_place *p = &g->place[i];
        if (p != but && p->there && p->col == col && p->row == row) {
            return true;
        }
    }
    return false;
}

/* The first free cell, down the first column and then the next; the last cell when none is. */
static void first_free(const struct deskgrid *g, const struct deskgrid_place *for_whom, int16_t *col, int16_t *row) {
    for (int32_t c = 0; c < g->cols; c++) {
        for (int32_t r = 0; r < g->rows; r++) {
            if (!taken(g, c, r, for_whom)) {
                *col = (int16_t)c, *row = (int16_t)r;
                return;
            }
        }
    }
    *col = (int16_t)(g->cols > 0 ? g->cols - 1 : 0), *row = (int16_t)(g->rows > 0 ? g->rows - 1 : 0);
}

/* A place for a key not known yet: a new entry, or the one of an icon that
 * went longest ago (the first such) when the table is full. NULL: all are there. */
static struct deskgrid_place *new_place(struct deskgrid *g, const char *key) {
    struct deskgrid_place *p = NULL;
    if (g->n < DESKGRID_MAX) {
        p = &g->place[g->n++];
    }
    for (uint32_t i = 0; p == NULL && i < g->n; i++) {
        p = !g->place[i].there ? &g->place[i] : NULL;
    }
    if (p != NULL) {
        *p = (struct deskgrid_place){.col = -1, .row = -1};
        snprintf(p->key, sizeof p->key, "%s", key);
    }
    return p;
}

void deskgrid_size(struct deskgrid *g, int32_t cols, int32_t rows) {
    g->cols = cols > 0 ? cols : 1, g->rows = rows > 0 ? rows : 1;
    for (uint32_t i = 0; i < g->n; i++) {
        struct deskgrid_place *p = &g->place[i];
        if (p->there && (!inside(g, p->col, p->row) || taken(g, p->col, p->row, p))) {
            first_free(g, p, &p->col, &p->row);
        }
    }
}

void deskgrid_set(struct deskgrid *g, const char *const *key, uint32_t n) {
    for (uint32_t i = 0; i < g->n; i++) {
        g->place[i].there = false;
    }
    for (uint32_t i = 0; i < n; i++) { /* first the ones that have a cell: they keep it */
        struct deskgrid_place *p = find(g, key[i]);
        if (p != NULL && inside(g, p->col, p->row) && !taken(g, p->col, p->row, p)) {
            p->there = true;
        }
    }
    for (uint32_t i = 0; i < n; i++) { /* then the new ones, into what is free */
        struct deskgrid_place *p = find(g, key[i]);
        p = p != NULL ? p : new_place(g, key[i]);
        if (p != NULL && !p->there) {
            first_free(g, p, &p->col, &p->row);
            p->there = true;
        }
    }
}

bool deskgrid_cell(const struct deskgrid *g, const char *key, int32_t *col, int32_t *row) {
    const struct deskgrid_place *p = find((struct deskgrid *)(uintptr_t)g, key);
    if (p == NULL || !p->there) {
        return false;
    }
    *col = p->col, *row = p->row;
    return true;
}

bool deskgrid_move(struct deskgrid *g, const char *key, int32_t col, int32_t row) {
    struct deskgrid_place *p = find(g, key);
    int32_t best = -1, best_col = 0, best_row = 0;
    if (p == NULL || !p->there) {
        return false;
    }
    col = col < 0 ? 0 : (col >= g->cols ? g->cols - 1 : col);
    row = row < 0 ? 0 : (row >= g->rows ? g->rows - 1 : row);
    for (int32_t c = 0; c < g->cols; c++) {
        for (int32_t r = 0; r < g->rows; r++) {
            int32_t far = abs(c - col) + abs(r - row);
            if (!taken(g, c, r, p) && (best < 0 || far < best)) {
                best = far, best_col = c, best_row = r;
            }
        }
    }
    if (best < 0 || (best_col == p->col && best_row == p->row)) {
        return false;
    }
    p->col = (int16_t)best_col, p->row = (int16_t)best_row;
    return true;
}

void deskgrid_pack(struct deskgrid *g, const char *const *key, uint32_t n) {
    uint32_t at = 0;
    for (uint32_t i = 0; i < g->n; i++) {
        if (g->place[i].there) {
            g->place[i].col = g->place[i].row = -1; /* off the grid until its turn */
        }
    }
    for (uint32_t i = 0; i < n; i++) {
        struct deskgrid_place *p = find(g, key[i]);
        if (p != NULL && p->there && p->col < 0) {
            p->col = (int16_t)(at / (uint32_t)g->rows < (uint32_t)g->cols ? at / (uint32_t)g->rows : (uint32_t)g->cols - 1u);
            p->row = (int16_t)(at % (uint32_t)g->rows);
            at++;
        }
    }
    for (uint32_t i = 0; i < g->n; i++) { /* one the order did not name */
        if (g->place[i].there && g->place[i].col < 0) {
            first_free(g, &g->place[i], &g->place[i].col, &g->place[i].row);
        }
    }
}

uint32_t deskgrid_standing(const struct deskgrid *g, const char **key, uint32_t room) {
    uint32_t n = 0;
    for (int32_t c = 0; c < g->cols; c++) {
        for (int32_t r = 0; r < g->rows; r++) {
            for (uint32_t i = 0; i < g->n && n < room; i++) {
                if (g->place[i].there && g->place[i].col == c && g->place[i].row == r) {
                    key[n++] = g->place[i].key;
                }
            }
        }
    }
    return n;
}

uint32_t deskgrid_text(const struct deskgrid *g, char *out, uint32_t room) {
    uint32_t at = 0;
    for (uint32_t i = 0; i < g->n; i++) {
        int n = snprintf(out + at, room - at, "%d %d %s\n", g->place[i].col, g->place[i].row, g->place[i].key);
        if (n < 0 || (uint32_t)n >= room - at) {
            break;
        }
        at += (uint32_t)n;
    }
    if (room != 0) {
        out[at] = '\0';
    }
    return at;
}

void deskgrid_take(struct deskgrid *g, const char *text) {
    char key[DESKGRID_KEY];
    int col = 0, row = 0;
    for (const char *line = text; line != NULL && *line != '\0'; line = strchr(line, '\n') != NULL ? strchr(line, '\n') + 1 : NULL) {
        struct deskgrid_place *p;
        if (sscanf(line, "%d %d %79[^\n]", &col, &row, key) != 3 || col < 0 || row < 0 || col > 1000 || row > 1000) {
            continue;
        }
        p = find(g, key);
        p = p != NULL ? p : new_place(g, key);
        if (p != NULL && !p->there) {
            p->col = (int16_t)col, p->row = (int16_t)row;
        }
    }
}
