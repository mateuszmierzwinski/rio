#include "tree.h"

#include <stdlib.h>
#include <string.h>

void tree_init(struct tree *t) {
    memset(t, 0, sizeof *t);
}

void tree_free(struct tree *t) {
    free(t->row);
    t->row = NULL, t->rows = 0;
}

/* The row an entry gives in the folder whose path is `depth` bytes long:
 * the entry itself, or the folder on the way to it. False when the entry is
 * not in that folder. */
static bool row_of(const struct entries *list, uint32_t i, const char *folder, size_t depth, struct tree_row *row) {
    const char *name = entries_name(list, i), *rest = name + depth, *slash;
    const struct entry *e = &list->e[i];
    if (strncmp(name, folder, depth) != 0 || rest[0] == '\0' || rest[0] == '/') {
        return false;
    }
    slash = strchr(rest, '/');
    *row = (struct tree_row){.name = rest, .length = (uint32_t)strlen(rest), .entry = i, .size = e->size, .time = e->time, .type = e->type};
    if (slash != NULL) {
        row->length = (uint32_t)(slash - rest);
        row->entry = TREE_NO_ENTRY, row->inside = 1, row->type = ENTRY_DIR;
    } else if (e->type == ENTRY_DIR) {
        row->size = 0;
    }
    return true;
}

static int compare_bytes(const struct tree_row *a, const struct tree_row *b) {
    uint32_t shorter = a->length < b->length ? a->length : b->length;
    int order = memcmp(a->name, b->name, shorter);
    return order != 0 ? order : (a->length > b->length) - (a->length < b->length);
}

static int by_bytes(const void *a, const void *b) {
    return compare_bytes(a, b);
}

/* Two rows of one name made one: a folder when either is, holding what both hold. */
static void merge(struct tree_row *into, const struct tree_row *other) {
    bool folder = into->type == ENTRY_DIR || other->type == ENTRY_DIR || other->inside != 0;
    if (other->entry != TREE_NO_ENTRY) {
        into->entry = other->entry;
        into->time = other->time;
    } else if (into->entry == TREE_NO_ENTRY && other->time > into->time) {
        into->time = other->time;
    }
    into->size = other->size > UINT64_MAX - into->size ? UINT64_MAX : into->size + other->size;
    into->inside += other->inside;
    into->type = folder ? ENTRY_DIR : into->type;
}

/* Rows sorted by name, those of one name merged; how many are left. */
static uint32_t merge_same_names(struct tree_row *row, uint32_t rows) {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < rows; i++) {
        if (kept != 0 && compare_bytes(&row[kept - 1u], &row[i]) == 0) {
            merge(&row[kept - 1u], &row[i]);
        } else {
            row[kept++] = row[i];
        }
    }
    return kept;
}

static char lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* By name, letters of either case together; names that differ only in case by their bytes. */
static int compare_names(const struct tree_row *a, const struct tree_row *b) {
    uint32_t shorter = a->length < b->length ? a->length : b->length;
    for (uint32_t i = 0; i < shorter; i++) {
        char x = lower(a->name[i]), y = lower(b->name[i]);
        if (x != y) {
            return (unsigned char)x < (unsigned char)y ? -1 : 1;
        }
    }
    return a->length != b->length ? (a->length > b->length) - (a->length < b->length) : compare_bytes(a, b);
}

static enum tree_sort sorting_by;
static bool sorting_backwards;

/* The order of two rows by the key being sorted by; the name settles what the key leaves equal. */
static int compare_by_key(const struct tree_row *a, const struct tree_row *b) {
    int order = 0;
    if (sorting_by == SORT_SIZE) {
        order = (a->size > b->size) - (a->size < b->size);
    } else if (sorting_by == SORT_DATE) {
        order = (a->time > b->time) - (a->time < b->time);
    } else if (sorting_by == SORT_KIND) {
        order = (a->type > b->type) - (a->type < b->type);
    }
    return order != 0 ? order : compare_names(a, b);
}

/* Folders before everything else, whichever way round the rest is. */
static int in_order(const void *a, const void *b) {
    const struct tree_row *x = a, *y = b;
    bool x_folder = x->type == ENTRY_DIR, y_folder = y->type == ENTRY_DIR;
    int order;
    if (x_folder != y_folder) {
        return x_folder ? -1 : 1;
    }
    order = compare_by_key(x, y);
    return sorting_backwards ? -order : order;
}

static void sort_rows(struct tree *t) {
    sorting_by = t->sort, sorting_backwards = t->backwards;
    if (t->rows > 1) {
        qsort(t->row, t->rows, sizeof *t->row, in_order);
    }
}

/* Every entry of the folder as a row, in the archive's order; how many. `row` has room for all entries. */
static uint32_t gather(const struct entries *list, const char *folder, struct tree_row *row) {
    size_t depth = strlen(folder);
    uint32_t rows = 0;
    for (uint32_t i = 0; i < list->n; i++) {
        if (row_of(list, i, folder, depth, &row[rows])) {
            rows++;
        }
    }
    return rows;
}

bool tree_show(struct tree *t, const struct entries *list, const char *folder) {
    size_t depth = strlen(folder);
    struct tree_row *row = list->n != 0 ? malloc((size_t)list->n * sizeof *row) : NULL;
    bool fits = depth < sizeof t->folder && (depth == 0 || folder[depth - 1u] == '/');
    char kept[TREE_PATH_MAX] = "";
    if (fits) {
        memcpy(kept, folder, depth + 1u); /* `folder` may be the tree's own text */
    }
    tree_free(t);
    t->folder[0] = '\0';
    if (!fits || (row == NULL && list->n != 0)) {
        free(row);
        return false;
    }
    memcpy(t->folder, kept, depth + 1u);
    t->rows = gather(list, t->folder, row);
    if (t->rows > 1) {
        qsort(row, t->rows, sizeof *row, by_bytes);
    }
    t->rows = merge_same_names(row, t->rows);
    t->row = row;
    sort_rows(t);
    return true;
}

bool tree_enter(struct tree *t, const struct entries *list, uint32_t row) {
    char folder[TREE_PATH_MAX + 1u];
    if (row >= t->rows || t->row[row].type != ENTRY_DIR || !tree_path(t, row, folder, TREE_PATH_MAX)) {
        return false;
    }
    strcat(folder, "/");
    return strlen(folder) < TREE_PATH_MAX && tree_show(t, list, folder);
}

bool tree_up(struct tree *t, const struct entries *list) {
    char folder[TREE_PATH_MAX];
    size_t length = strlen(t->folder);
    if (length == 0) {
        return false;
    }
    memcpy(folder, t->folder, length + 1u);
    length--;
    while (length > 0 && folder[length - 1u] != '/') {
        length--;
    }
    folder[length] = '\0';
    return tree_show(t, list, folder);
}

void tree_sort_by(struct tree *t, enum tree_sort sort) {
    t->backwards = t->sort == sort ? !t->backwards : false;
    t->sort = sort;
    sort_rows(t);
}

bool tree_path(const struct tree *t, uint32_t row, char *out, size_t room) {
    size_t depth = strlen(t->folder);
    if (row >= t->rows || depth + t->row[row].length + 1u > room) {
        return false;
    }
    memcpy(out, t->folder, depth);
    memcpy(out + depth, t->row[row].name, t->row[row].length);
    out[depth + t->row[row].length] = '\0';
    return true;
}
