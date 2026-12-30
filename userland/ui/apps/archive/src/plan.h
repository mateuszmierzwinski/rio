/* plan: what an extraction will do, worked out from the archive's entries
 * before any of it is done: which entries are wanted, how much they unpack
 * to, which links point outside the folder and are left out, and whether a
 * name refuses the whole of it. Pure. */
#ifndef RIO_ARCHIVE_PLAN_H
#define RIO_ARCHIVE_PLAN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "entries.h"
#include "safe.h"

#define PLAN_LEFT_MAX 64u /* links left out by name; an archive with more of them is not extracted */

struct plan {
    uint64_t wanted;              /* entries to extract */
    uint64_t unpacked;            /* and their bytes */
    uint32_t left[PLAN_LEFT_MAX]; /* the entries left out: links pointing outside */
    uint32_t lefts;
    bool too_many_links;          /* more such links than can be left out by name: refused */
    bool bad_name;                /* an entry's name refuses the extraction */
    uint32_t bad_entry;
    enum safe_name why;
};

/* Whether an entry named `name` is among those wanted: every entry when
 * `onlys` is 0, else one of `only` itself or anything inside it ("a" wants
 * "a" and "a/b", not "ab"). */
bool plan_wants(const char *name, const char *const *only, size_t onlys);

/* The plan for extracting `only` (or everything) from the entries. */
void plan_make(struct plan *p, const struct entries *list, const char *const *only, size_t onlys);

/* Whether the plan refuses the extraction. */
bool plan_refused(const struct plan *p);

/* The names of the entries left out, into `names` (room for PLAN_LEFT_MAX); how many. */
size_t plan_left_names(const struct plan *p, const struct entries *list, const char **names);

/* Whether everything in the archive is in one thing at its top: one file,
 * or one folder. It can then be extracted straight beside the archive. */
bool plan_one_at_the_top(const struct entries *list);

#endif
