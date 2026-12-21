#include "kernel/namedarea.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/area.h"
#include "core/areapolicy.h"
#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/procfs.h"
#include "kernel/uspace.h"
#include "kernel/xfsmount.h"
#include "lib/kfmt.h"

#define DEVICE_PREFIX "/dev/area/"
#define MAJOR 240u      /* Linux's "local/experimental", as /dev/rio-test's */
#define MINOR_POLICY 32u
#define MINOR_FIRST 64u
#define GROUP_OTHER_WRITE 0022u
#define MEASURED_MAX 16u

/* One named area. Its device node stays once made (devices are never taken
 * away), so a dropped name refuses opens until it is loaded again. Everything
 * here is touched under the kernel lock. */
struct named {
    char name[AREAPOLICY_NAME_MAX + 1u];
    char device[sizeof DEVICE_PREFIX + AREAPOLICY_NAME_MAX];
    struct area *area; /* NULL: dropped, or never loaded */
    uint64_t bytes;
    uint32_t members, attaches;
    struct areapolicy_member member[AREAPOLICY_MEMBERS_MAX];
    bool has_device;
};

/* A file's hash, kept per inode and size: hashing a program is milliseconds a
 * megabyte, and it is asked at every attach. */
struct measured {
    char path[AREAPOLICY_PATH_MAX + 1u];
    uint64_t ino, size;
    uint8_t sha256[32];
};

static struct named table[NAMEDAREA_MAX];
static struct measured measured[MEASURED_MAX];
static uint32_t measured_next;

static bool same_text(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++, b++;
    }
    return *a == *b;
}

static void copy_text(char *to, const char *from, size_t room) {
    size_t i = 0;
    for (; i + 1u < room && from[i] != '\0'; i++) {
        to[i] = from[i];
    }
    to[i] = '\0';
}

static struct named *find(const char *name) {
    for (uint32_t i = 0; i < NAMEDAREA_MAX; i++) {
        if (table[i].name[0] != '\0' && same_text(table[i].name, name)) {
            return &table[i];
        }
    }
    return NULL;
}

static struct named *free_slot(void) {
    for (uint32_t i = 0; i < NAMEDAREA_MAX; i++) {
        if (table[i].name[0] == '\0') {
            return &table[i];
        }
    }
    return NULL;
}

/* ── who may attach ───────────────────────────────────────────────────────── */

/* The hash of the file at `path` as it is (inode and size), from the cache or
 * taken now. */
static int hash_of(const char *path, uint64_t ino, uint64_t size, uint8_t out[32]) {
    struct measured *m;
    uint64_t hashed_size = 0;
    for (uint32_t i = 0; i < MEASURED_MAX; i++) {
        if (measured[i].ino == ino && measured[i].size == size && same_text(measured[i].path, path)) {
            for (uint32_t k = 0; k < 32u; k++) {
                out[k] = measured[i].sha256[k];
            }
            return KERR_OK;
        }
    }
    m = &measured[measured_next++ % MEASURED_MAX];
    int rc = xfsmount_hash_file(path, m->sha256, &hashed_size);
    if (rc != KERR_OK || hashed_size != size) {
        m->path[0] = '\0', m->ino = 0;
        return rc != KERR_OK ? rc : KERR_ACCES;
    }
    copy_text(m->path, path, sizeof m->path), m->ino = ino, m->size = size;
    return hash_of(path, ino, size, out);
}

static bool same_hash(const uint8_t a[32], const uint8_t b[32]) {
    uint8_t diff = 0;
    for (uint32_t i = 0; i < 32u; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

/* Whether the running process is the program member m names: its executable,
 * unchanged since it started, root's and writable by root alone, and, for a
 * measured member, with the hash the policy names. */
static bool is_member(const struct uproc *p, const struct areapolicy_member *m) {
    uint64_t ino = 0, size = 0;
    uint32_t uid = 1, mode = GROUP_OTHER_WRITE;
    uint8_t hash[32];
    if (!same_text(p->exe, m->path) || p->exe_ino == 0 ||
        xfsmount_identity(m->path, &ino, &size, &uid, &mode) != KERR_OK) {
        return false;
    }
    if (ino != p->exe_ino || size != p->exe_size || uid != 0 || (mode & GROUP_OTHER_WRITE) != 0) {
        return false;
    }
    return !m->measured || (hash_of(m->path, ino, size, hash) == KERR_OK && same_hash(hash, m->sha256));
}

/* The member entry the caller is, wanting to write or not; NULL when none. */
static const struct areapolicy_member *member_for(const struct named *n, const struct uproc *p, bool writes) {
    for (uint32_t i = 0; i < n->members; i++) {
        if ((!writes || n->member[i].writes) && is_member(p, &n->member[i])) {
            return &n->member[i];
        }
    }
    return NULL;
}

/* ── the devices ──────────────────────────────────────────────────────────── */

static int32_t area_open(struct file *f) {
    struct named *n = f->priv;
    const struct uproc *p = uspace_current();
    bool writes = (f->flags & O_ACCMODE) != O_RDONLY;
    if (n->area == NULL) {
        return KERR_NOENT;
    }
    if (p == NULL || member_for(n, p, writes) == NULL) {
        return KERR_ACCES;
    }
    n->attaches++;
    return KERR_OK;
}

/* The area itself: the mapping holds it, so a drop leaves a mapped program
 * its memory (it is memory of its own from then on). */
static struct area *area_map_area(struct file *f, uint64_t offset, uint64_t *inside) {
    const struct named *n = f->priv;
    if (n->area == NULL || offset >= n->bytes) {
        return NULL;
    }
    *inside = offset;
    return n->area;
}

static int32_t area_map_page(struct file *f, uint64_t offset, phys_t *phys) {
    (void)f, (void)offset, (void)phys;
    return KERR_INVAL; /* only through the area */
}

static const struct file_ops area_ops = {
    .open = area_open,
    .map_area = area_map_area,
    .map_page = area_map_page,
};

/* Its node, the first time the name is loaded: everyone may try to open it
 * (0666); the policy, not the bits, decides. */
static int give_device(struct named *n, uint32_t slot) {
    struct chardev d = {.ops = &area_ops, .priv = n, .owner = {.mode = 0666u}, .major = MAJOR,
                        .minor = MINOR_FIRST + slot};
    int rc;
    if (n->has_device) {
        return KERR_OK;
    }
    kfmt_snprintf(n->device, sizeof n->device, "%s%s", DEVICE_PREFIX, n->name);
    d.path = n->device;
    rc = chardev_register(&d);
    n->has_device = rc == KERR_OK;
    return rc;
}

/* ── the policy ───────────────────────────────────────────────────────────── */

static uint64_t pages_of(uint64_t bytes) {
    return (bytes + AREA_PAGE - 1u) / AREA_PAGE * AREA_PAGE;
}

static int make_area(struct named *n, uint64_t bytes) {
    const struct area_request want = {.name = n->name, .bytes = bytes, .lock = AREA_FULL_LOCK,
                                      .cache = AREA_CACHED, .owner = 0};
    int rc = area_create(&want, &n->area);
    n->bytes = rc == KERR_OK ? bytes : 0u;
    return rc;
}

static void set_members(struct named *n, const struct areapolicy_line *l) {
    n->members = l->members;
    for (uint32_t i = 0; i < l->members; i++) {
        n->member[i] = l->member[i];
    }
}

/* A name loaded, or its members (and size, while nobody maps it) changed. */
static int load(const struct areapolicy_line *l) {
    struct named *n = find(l->name);
    uint64_t bytes = pages_of(l->size);
    int rc = KERR_OK;
    if (n == NULL && (n = free_slot()) == NULL) {
        return KERR_NOSPC;
    }
    if (n->area != NULL && n->bytes != bytes) {
        if (n->area->mapped != 0) {
            return KERR_BUSY;
        }
        (void)area_delete(n->area);
        n->area = NULL;
    }
    copy_text(n->name, l->name, sizeof n->name);
    rc = n->area == NULL ? make_area(n, bytes) : KERR_OK;
    rc = rc != KERR_OK ? rc : give_device(n, (uint32_t)(n - table));
    if (rc == KERR_OK) {
        set_members(n, l);
    }
    return rc;
}

static int drop(const struct areapolicy_line *l) {
    struct named *n = find(l->name);
    if (n == NULL || n->area == NULL) {
        return KERR_NOENT;
    }
    (void)area_delete(n->area); /* its mappings keep it while they last */
    n->area = NULL, n->bytes = 0, n->members = 0;
    return KERR_OK;
}

/* Every kept measurement forgotten: a policy written is the moment programs
 * were (re)installed, and a file rewritten in place keeps its inode and may
 * keep its size, which is all the cache can tell files apart by (found on the
 * board, 2026-12-21: reinstalled members were refused on their old hashes). */
static void forget_measurements(void) {
    for (uint32_t i = 0; i < MEASURED_MAX; i++) {
        measured[i].path[0] = '\0', measured[i].ino = 0, measured[i].size = 0;
    }
}

int namedarea_apply(const char *text, uint32_t n) {
    static struct areapolicy_line line; /* 4 KiB: off the stack; under the kernel lock */
    if (areapolicy_parse(text, n, &line) != 0) {
        return KERR_INVAL;
    }
    forget_measurements();
    return line.op == AREAPOLICY_DROP ? drop(&line) : load(&line);
}

/* A line a write, root only (the node is 0600 root's, and asked again). */
static int32_t policy_write(struct file *f, const void *buf, uint32_t n) {
    char *text;
    int rc;
    (void)f;
    if (uspace_euid() != 0) {
        return KERR_PERM;
    }
    if (n == 0 || n > NAMEDAREA_LINE_MAX) {
        return KERR_INVAL;
    }
    text = kmalloc(n);
    if (text == NULL) {
        return KERR_NOMEM;
    }
    rc = uspace_copy_in(text, (virt_t)(uintptr_t)buf, n) != KERR_OK ? KERR_FAULT : namedarea_apply(text, n);
    kfree(text);
    return rc == KERR_OK ? (int32_t)n : rc;
}

static const struct file_ops policy_ops = {
    .write = policy_write,
};

/* ── /proc/areas ──────────────────────────────────────────────────────────── */

static uint32_t list_one(const struct named *n, char *out, uint32_t room) {
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "%s %llu bytes, %u attaches, %u mapped:", n->name,
                                          (unsigned long long)n->bytes, n->attaches, n->area->mapped);
    for (uint32_t i = 0; i < n->members && at < room; i++) {
        at += (uint32_t)kfmt_snprintf(out + at, room - at, " %s=%s%s", n->member[i].writes ? "rw" : "ro",
                                      n->member[i].path, n->member[i].measured ? " (measured)" : " (by path)");
    }
    return at < room ? at + (uint32_t)kfmt_snprintf(out + at, room - at, "\n") : at;
}

static uint32_t areas_file(char *out, uint32_t room) {
    uint32_t at = 0;
    for (uint32_t i = 0; i < NAMEDAREA_MAX && at < room; i++) {
        if (table[i].area != NULL) {
            at += list_one(&table[i], out + at, room - at);
        }
    }
    return at < room ? at : room;
}

int namedarea_install(void) {
    static const struct chardev policy = {.path = "/dev/area-policy", .ops = &policy_ops,
                                          .owner = {.mode = 0600u}, .major = MAJOR, .minor = MINOR_POLICY};
    int rc = chardev_register(&policy);
    return rc != KERR_OK ? rc : procfs_add("/proc/areas", areas_file);
}
