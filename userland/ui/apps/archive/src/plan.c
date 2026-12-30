#include "plan.h"

#include <string.h>

bool plan_wants(const char *name, const char *const *only, size_t onlys) {
    for (size_t i = 0; i < onlys; i++) {
        size_t n = strlen(only[i]);
        if (n != 0 && strncmp(name, only[i], n) == 0 && (name[n] == '\0' || name[n] == '/')) {
            return true;
        }
    }
    return onlys == 0;
}

/* One wanted entry taken into the plan. */
static void plan_entry(struct plan *p, const struct entries *list, uint32_t i) {
    const struct entry *e = &list->e[i];
    enum safe_name what = safe_name(entries_name(list, i));
    if (what != NAME_FINE && !p->bad_name) {
        p->bad_name = true, p->bad_entry = i, p->why = what;
    }
    if (e->type == ENTRY_LINK && !safe_link(entries_name(list, i), entries_link(list, i))) {
        if (p->lefts < PLAN_LEFT_MAX) {
            p->left[p->lefts++] = i;
        } else {
            p->too_many_links = true;
        }
        return;
    }
    p->wanted++;
    p->unpacked = e->size > UINT64_MAX - p->unpacked ? UINT64_MAX : p->unpacked + e->size;
}

void plan_make(struct plan *p, const struct entries *list, const char *const *only, size_t onlys) {
    uint64_t kept_bytes;
    memset(p, 0, sizeof *p);
    for (uint32_t i = 0; i < list->n; i++) {
        if (plan_wants(entries_name(list, i), only, onlys)) {
            plan_entry(p, list, i);
        }
    }
    if (onlys == 0 && list->more != 0) {
        kept_bytes = p->unpacked;
        p->wanted += list->more;
        p->unpacked = list->unpacked >= kept_bytes ? list->unpacked : kept_bytes; /* the uncounted entries' bytes too */
    }
}

bool plan_refused(const struct plan *p) {
    return p->bad_name || p->too_many_links;
}

size_t plan_left_names(const struct plan *p, const struct entries *list, const char **names) {
    for (uint32_t i = 0; i < p->lefts; i++) {
        names[i] = entries_name(list, p->left[i]);
    }
    return p->lefts;
}

/* The length of a name's first part. */
static size_t top_length(const char *name) {
    const char *slash = strchr(name, '/');
    return slash != NULL ? (size_t)(slash - name) : strlen(name);
}

bool plan_one_at_the_top(const struct entries *list) {
    const char *first = entries_name(list, 0);
    size_t n = top_length(first);
    if (list->n == 0 || list->more != 0) {
        return false;
    }
    for (uint32_t i = 1; i < list->n; i++) {
        const char *name = entries_name(list, i);
        if (top_length(name) != n || memcmp(name, first, n) != 0) {
            return false;
        }
    }
    return true;
}
