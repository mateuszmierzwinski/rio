/* taskpath — see taskpath.h. */
#include "core/taskpath.h"

#include <stdbool.h>
#include <stddef.h>

/* Where `path` goes on after `word`, or NULL when it does not start so. */
static const char *after(const char *path, const char *word) {
    while (*word != '\0' && *path == *word) {
        path++;
        word++;
    }
    return *word == '\0' ? path : NULL;
}

/* An id, and where the path goes on after it; NULL for anything else. */
static const char *id_at(const char *p, uint32_t *out) {
    uint32_t v = 0;
    if (*p < '1' || *p > '9') {
        return NULL;
    }
    while (*p >= '0' && *p <= '9') {
        if (v > 99999999u) {
            return NULL;
        }
        v = v * 10u + (uint32_t)(*p++ - '0');
    }
    *out = v;
    return p;
}

/* What follows "/proc/<pid>". */
static enum task_part part_at(const char *p, uint32_t *tid) {
    const char *rest = after(p, "/comm");
    if (rest != NULL && *rest == '\0') {
        return TASK_COMM;
    }
    rest = after(p, "/task");
    if (rest == NULL || *rest == '\0') {
        return rest == NULL ? TASK_NONE : TASK_LIST;
    }
    rest = *rest == '/' ? id_at(rest + 1, tid) : NULL;
    if (rest == NULL || *rest == '\0') {
        return rest == NULL ? TASK_NONE : TASK_THREAD;
    }
    rest = after(rest, "/comm");
    return rest != NULL && *rest == '\0' ? TASK_COMM : TASK_NONE;
}

struct task_path taskpath_parse(const char *path) {
    struct task_path out = {TASK_NONE, 0, 0};
    const char *p = after(path, "/proc/"), *rest;
    if (p == NULL) {
        return out;
    }
    rest = after(p, "self");
    rest = rest != NULL ? rest : id_at(p, &out.pid);
    out.part = rest != NULL ? part_at(rest, &out.tid) : TASK_NONE;
    return out.part != TASK_NONE ? out : (struct task_path){TASK_NONE, 0, 0};
}
