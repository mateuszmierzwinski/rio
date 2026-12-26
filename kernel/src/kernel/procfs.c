#include "kernel/procfs.h"

#include <stddef.h>
#include <stdint.h>

#include "core/errno.h"

/* How many `/proc` files there may be: state a person or a script reads.
 *
 * **A full table is counted, and the boot says so** (2026-12-26, `main.c`). It was 72,
 * the instruments of a few days filled it, and the file refused was the
 * first of the display card's, late in the boot: `/dev/dri/card1` was gone
 * with it, with one line in a boot log nobody was reading.
 * `procfs_refused()` counts them. */
#define PROCFS_MAX_FILES 160u

struct entry {
    const char *path;
    procfs_fn fn;
    bool link; /* a symbolic link whose target fn writes */
    procfs_write_fn write; /* NULL: read-only */
};

static struct entry files[PROCFS_MAX_FILES];
static uint32_t count, refused;

uint32_t procfs_refused(void) {
    return refused;
}

uint32_t procfs_files(void) {
    return count;
}

static bool same(const char *a, const char *b) {
    uint32_t i = 0;
    while (a[i] != '\0' && a[i] == b[i]) {
        i++;
    }
    return a[i] == b[i];
}

/* add_entry registers path as a file, or a link, made by fn. */
static int add_entry(const char *path, procfs_fn fn, bool link) {
    if (path == NULL || fn == NULL) {
        return KERR_INVAL;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (same(files[i].path, path)) {
            /* **Replaced rather than added twice.** Two generators for one
             * path is a file whose content depends on which entry is found
             * first, and nothing above would report the ambiguity. */
            files[i].fn = fn;
            files[i].link = link;
            return KERR_OK;
        }
    }
    if (count == PROCFS_MAX_FILES) {
        refused++;
        return KERR_NOSPC;
    }
    files[count] = (struct entry){path, fn, link, NULL};
    count++;
    return KERR_OK;
}

int procfs_add(const char *path, procfs_fn fn) {
    return add_entry(path, fn, false);
}

int procfs_add_link(const char *path, procfs_fn fn) {
    return add_entry(path, fn, true);
}

int procfs_add_writer(const char *path, procfs_write_fn fn) {
    for (uint32_t i = 0; i < count && fn != NULL; i++) {
        if (same(files[i].path, path) && !files[i].link) {
            files[i].write = fn;
            return KERR_OK;
        }
    }
    return fn == NULL ? KERR_INVAL : KERR_NOENT;
}

procfs_write_fn procfs_writer(const char *path) {
    for (uint32_t i = 0; path != NULL && i < count; i++) {
        if (same(files[i].path, path)) {
            return files[i].write;
        }
    }
    return NULL;
}

procfs_write_fn procfs_writer_for(const char *path, uint32_t caller) {
    char self[PROCFS_PATH_MAX];
    uint32_t pid = 0;
    procfs_write_fn fn = procfs_writer(path);
    if (fn == NULL && path != NULL && procfs_translate(path, self, &pid) && pid == caller && pid != 0u) {
        fn = procfs_writer(self);
    }
    return fn;
}

bool procfs_written_word(const char *text, uint32_t n, const char *word) {
    uint32_t i = 0;
    while (word[i] != '\0' && i < n && text[i] == word[i]) {
        i++;
    }
    if (word[i] != '\0') {
        return false;
    }
    for (; i < n; i++) {
        if (text[i] != '\n' && text[i] != ' ' && text[i] != '\0') {
            return false;
        }
    }
    return true;
}

/* Whose `/proc/self` a generator is describing: 0 for the caller. */
static uint32_t subject;
static uint32_t (*uid_of)(uint32_t pid);
static const char *(*name_of)(uint32_t pid);

void procfs_set_name_of(const char *(*source)(uint32_t pid)) {
    name_of = source;
}

const char *procfs_name_of(uint32_t pid) {
    return name_of != NULL ? name_of(pid) : NULL;
}

void procfs_set_uid_of(uint32_t (*source)(uint32_t pid)) {
    uid_of = source;
}

uint32_t procfs_subject(void) {
    return subject;
}

uint32_t procfs_uid_of(uint32_t pid) {
    return uid_of != NULL ? uid_of(pid) : UINT32_MAX;
}

/* Whether `path` starts with `prefix`; where it continues. */
static const char *after(const char *path, const char *prefix) {
    uint32_t i = 0;
    while (prefix[i] != '\0' && path[i] == prefix[i]) {
        i++;
    }
    return prefix[i] == '\0' ? path + i : NULL;
}

/* A decimal number ending at '/'; where the rest begins, or NULL. */
static const char *number(const char *p, uint32_t *out) {
    uint32_t v = 0, n = 0;
    while (p[n] >= '0' && p[n] <= '9' && v < 100000000u) {
        v = v * 10u + (uint32_t)(p[n++] - '0');
    }
    *out = v;
    return n > 0 && p[n] == '/' ? p + n + 1u : NULL;
}

static bool copy_joined(const char *head, const char *rest, char *out) {
    uint32_t n = 0;
    for (uint32_t i = 0; head[i] != '\0'; i++) {
        out[n++] = head[i];
    }
    for (uint32_t i = 0; rest[i] != '\0'; i++) {
        if (n + 1u >= PROCFS_PATH_MAX) {
            return false;
        }
        out[n++] = rest[i];
    }
    out[n] = '\0';
    return true;
}

/* "<name>/<pid>/..." for a live pid running under exactly that name: the
 * rest after the pid. A name never holds a '/', so the first one ends it. */
static const char *named(const char *rest, uint32_t *pid) {
    const char *name = NULL;
    uint32_t n = 0;
    while (rest[n] != '\0' && rest[n] != '/') {
        n++;
    }
    if (n == 0 || rest[n] != '/') {
        return NULL;
    }
    const char *tail = number(rest + n + 1u, pid);
    name = tail != NULL ? procfs_name_of(*pid) : NULL;
    for (uint32_t i = 0; name != NULL && i < n; i++) {
        name = name[i] == rest[i] ? name : NULL;
    }
    return name != NULL && name[n] == '\0' ? tail : NULL;
}

bool procfs_translate(const char *path, char *out, uint32_t *pid) {
    const char *rest;
    uint32_t uid = 0;
    if (uid_of == NULL) {
        return false;
    }
    if ((rest = after(path, "/proc/ps/by-pid/")) != NULL &&
        (rest = number(rest, pid)) != NULL && uid_of(*pid) != UINT32_MAX) {
        return copy_joined("/proc/self/ps/", rest, out);
    }
    if ((rest = after(path, "/proc/ps/by-user/")) != NULL &&
        (rest = number(rest, &uid)) != NULL && (rest = number(rest, pid)) != NULL &&
        uid_of(*pid) == uid) {
        return copy_joined("/proc/self/ps/", rest, out);
    }
    if ((rest = after(path, "/proc/ps/by-name/")) != NULL && (rest = named(rest, pid)) != NULL) {
        return copy_joined("/proc/self/ps/", rest, out);
    }
    if ((rest = after(path, "/proc/")) != NULL && (rest = number(rest, pid)) != NULL &&
        uid_of(*pid) != UINT32_MAX) {
        return copy_joined("/proc/self/", rest, out);
    }
    return false;
}

static int find(const char *path) {
    for (uint32_t i = 0; i < count; i++) {
        if (same(files[i].path, path)) {
            return (int)i;
        }
    }
    return -1;
}

static procfs_descriptor_fn descriptors;

void procfs_set_descriptors(procfs_descriptor_fn fn) {
    descriptors = fn;
}

uint32_t procfs_descriptor(uint32_t pid, uint32_t n, char *out, uint32_t room) {
    return descriptors != NULL ? descriptors(pid, n, out, room) : 0;
}

/* fd_rest is what follows "/proc/self/fd" in path, after the /proc/<pid>
 * translation: "" for the directory, "/<n>" for a link in it, or false. */
static bool fd_rest(const char *path, char *rest, uint32_t *pid) {
    char self[PROCFS_PATH_MAX];
    const char *tail = after(path, "/proc/self/fd");
    *pid = 0;
    if (tail == NULL && procfs_translate(path, self, pid)) {
        tail = after(self, "/proc/self/fd");
    }
    for (uint32_t i = 0; tail != NULL && i < 8u; i++) {
        rest[i] = tail[i];
        if (tail[i] == '\0') {
            return true;
        }
    }
    return false;
}

bool procfs_fd_dir(const char *path, uint32_t *pid) {
    char rest[8];
    return descriptors != NULL && fd_rest(path, rest, pid) && rest[0] == '\0';
}

bool procfs_fd_number(const char *path, uint32_t *pid, uint32_t *n) {
    char rest[8];
    uint32_t i = 1u;
    *n = 0;
    if (!fd_rest(path, rest, pid) || rest[0] != '/' || rest[1] == '\0' || (rest[1] == '0' && rest[2] != '\0')) {
        return false;
    }
    for (; rest[i] >= '0' && rest[i] <= '9'; i++) {
        *n = *n * 10u + (uint32_t)(rest[i] - '0');
    }
    return rest[i] == '\0';
}

/* fd_link writes what the link /proc/<pid>/fd/<n> points at; 0 when path is
 * not one. */
static uint32_t fd_link(const char *path, char *out, uint32_t room) {
    uint32_t pid = 0, n = 0;
    return procfs_fd_number(path, &pid, &n) ? procfs_descriptor(pid, n, out, room) : 0;
}

/* is_fd_link: whether path is a link to an open descriptor. */
static bool is_fd_link(const char *path) {
    char target[PROCFS_TARGET_MAX];
    return fd_link(path, target, sizeof target) != 0;
}

static const struct procfs_threads *threads;

void procfs_set_threads(const struct procfs_threads *t) {
    threads = t;
}

uint32_t procfs_thread_at(uint32_t pid, uint32_t index) {
    return threads != NULL ? threads->at(pid, index) : 0;
}

struct task_path procfs_task(const char *path) {
    struct task_path t = taskpath_parse(path);
    char name[32];
    if (t.part != TASK_NONE &&
        (threads == NULL || threads->name(t.pid, t.tid, name, sizeof name) == 0)) {
        t.part = TASK_NONE;
    }
    return t;
}

bool procfs_has(const char *path) {
    char self[PROCFS_PATH_MAX];
    uint32_t pid = 0;
    if (is_fd_link(path) || procfs_task(path).part == TASK_COMM) {
        return true;
    }
    return find(path) >= 0 || (procfs_translate(path, self, &pid) && find(self) >= 0);
}

int procfs_generate(const char *path, char *out, uint32_t room, uint32_t *wrote) {
    char self[PROCFS_PATH_MAX];
    uint32_t pid = 0;
    struct task_path task = procfs_task(path);
    int i = find(path);
    if (task.part == TASK_COMM) {
        *wrote = threads->name(task.pid, task.tid, out, room);
        return KERR_OK;
    }
    if (i < 0 && (*wrote = fd_link(path, out, room)) != 0) {
        return KERR_OK;
    }
    if (i < 0 && procfs_translate(path, self, &pid)) {
        i = find(self);
    }
    if (i < 0) {
        return KERR_NOENT;
    }
    subject = pid;
    *wrote = files[i].fn(out, room);
    subject = 0;
    return KERR_OK;
}

/* The leaf of each registered path, for listing `/proc` itself. The paths
 * are all `/proc/<name>`, so the leaf is what follows the last separator —
 * computed rather than stored, because storing it would be a second copy of
 * the same string to keep in step. */
const char *procfs_name_at(uint32_t index) {
    const char *path;
    uint32_t cut = 0;
    if (index >= count) {
        return NULL;
    }
    path = files[index].path;
    for (uint32_t i = 0; path[i] != '\0'; i++) {
        if (path[i] == '/') {
            cut = i + 1u;
        }
    }
    return path + cut;
}

const char *procfs_path_at(uint32_t index) {
    return index < count ? files[index].path : NULL;
}

/* find_any finds path directly or through the /proc/<pid> translation, and
 * says whose it is in *pid (0: the caller). */
static int find_any(const char *path, uint32_t *pid) {
    char self[PROCFS_PATH_MAX];
    int i = find(path);
    *pid = 0;
    if (i < 0 && procfs_translate(path, self, pid)) {
        i = find(self);
    }
    return i;
}

bool procfs_is_link(const char *path) {
    uint32_t pid;
    int i = find_any(path, &pid);
    return i >= 0 ? files[i].link : is_fd_link(path);
}

int procfs_readlink(const char *path, char *buf, uint32_t max, uint32_t *got) {
    char text[PROCFS_TARGET_MAX];
    uint32_t wrote = 0;
    if (!procfs_is_link(path)) {
        return KERR_NOENT;
    }
    int rc = procfs_generate(path, text, sizeof text, &wrote);
    if (rc != KERR_OK) {
        return rc;
    }
    if (wrote == 0) {
        return KERR_ACCES;
    }
    *got = wrote < max ? wrote : max;
    for (uint32_t i = 0; i < *got; i++) {
        buf[i] = text[i];
    }
    return KERR_OK;
}
