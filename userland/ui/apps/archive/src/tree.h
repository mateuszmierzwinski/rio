/* tree: an archive's flat list of names shown as folders to walk. For one
 * folder inside the archive it gives the rows there: each file, and each
 * folder once, whether the archive has an entry for the folder itself or
 * only for things inside it. A folder's size is that of everything in it.
 * Folders come first; within them and within the files the rows are in the
 * order asked for. Pure. */
#ifndef RIO_ARCHIVE_TREE_H
#define RIO_ARCHIVE_TREE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "entries.h"

#define TREE_NO_ENTRY UINT32_MAX
#define TREE_PATH_MAX (ENTRY_NAME_MAX + 2u)

enum tree_sort { SORT_NAME = 0, SORT_SIZE = 1, SORT_DATE = 2, SORT_KIND = 3, SORT_KEYS = 4 };

struct tree_row {
    const char *name; /* in the entries' text: not ended by a 0, `length` bytes */
    uint32_t length;
    uint32_t entry;   /* the archive's entry for this row itself, or TREE_NO_ENTRY for a folder that has none */
    uint32_t inside;  /* entries in the folder, at any depth; 0 for what is no folder */
    uint64_t size;
    int64_t time;
    uint8_t type;     /* enum entry_type */
};

struct tree {
    struct tree_row *row;
    uint32_t rows;
    char folder[TREE_PATH_MAX]; /* where we are: "" at the top, else "a/b/" */
    enum tree_sort sort;
    bool backwards;             /* largest, newest or last name first */
};

/* Before anything else: an empty tree at the top, by name. */
void tree_init(struct tree *t);
void tree_free(struct tree *t);

/* The rows of `folder` ("" or a path ending in "/"). False without memory
 * or for a path too long: the tree is then empty, at the top. */
bool tree_show(struct tree *t, const struct entries *list, const char *folder);

/* Into the folder at `row`; false when the row is no folder. */
bool tree_enter(struct tree *t, const struct entries *list, uint32_t row);

/* Out to the folder above; false at the top. */
bool tree_up(struct tree *t, const struct entries *list);

/* The rows put in this order. Asking for the order they are in already turns it round. */
void tree_sort_by(struct tree *t, enum tree_sort sort);

/* A row's whole name in the archive (the folder and its own name) into `out`. False for no such row or too little room. */
bool tree_path(const struct tree *t, uint32_t row, char *out, size_t room);

#endif
