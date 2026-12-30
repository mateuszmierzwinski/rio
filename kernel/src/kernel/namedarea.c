#include "kernel/namedarea.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/area.h"
#include "core/areapolicy.h"
#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/membership.h"
#include "kernel/ports.h"
#include "kernel/procfs.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"
#include "lib/ktext.h"

#define DEVICE_PREFIX "/dev/area/"
#define MAJOR 240u      /* Linux's "local/experimental", as /dev/rio-test's */
#define MINOR_POLICY 32u
#define MINOR_FIRST 64u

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

static struct named table[NAMEDAREA_MAX];

static struct named *find(const char *name) {
    for (uint32_t i = 0; i < NAMEDAREA_MAX; i++) {
        if (table[i].name[0] != '\0' && ktext_same(table[i].name, name)) {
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

/* The member entry the caller is, wanting to write or not; NULL when none. */
static const struct areapolicy_member *member_for(const struct named *n, const struct uproc *p, bool writes) {
    for (uint32_t i = 0; i < n->members; i++) {
        if ((!writes || n->member[i].writes) && membership_holds(p, &n->member[i])) {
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

static int32_t (*gpu_export)(struct area *part);

void namedarea_set_gpu_export(int32_t (*export)(struct area *part)) {
    gpu_export = export;
}

/* The request's range, read from the program and held inside the area. */
static int32_t range_of(const struct named *n, virt_t arg, struct namedarea_range *r) {
    if (uspace_copy_in(r, arg, sizeof *r) != KERR_OK) {
        return KERR_FAULT;
    }
    return n->area != NULL && r->bytes != 0 && r->offset < n->bytes && r->bytes <= n->bytes - r->offset ? KERR_OK
                                                                                                         : KERR_INVAL;
}

static int32_t gpu_part(struct file *f, virt_t arg) {
    struct named *n = f->priv;
    struct namedarea_range r;
    struct area *part = NULL;
    int32_t rc = range_of(n, arg, &r);
    if (gpu_export == NULL) {
        return KERR_NOTTY;
    }
    if ((f->flags & O_ACCMODE) == O_RDONLY) {
        return KERR_ACCES;
    }
    rc = rc != KERR_OK ? rc : area_part(n->area, r.offset, r.bytes, "window_picture", 0, &part);
    if (rc != KERR_OK) {
        return rc;
    }
    area_sync_for_device(part, 0, r.bytes);
    return gpu_export(part);
}

static int32_t fresh(struct file *f, virt_t arg) {
    struct named *n = f->priv;
    struct namedarea_range r;
    int32_t rc = range_of(n, arg, &r);
    if (rc == KERR_OK) {
        area_sync_for_cpu(n->area, r.offset, r.bytes);
    }
    return rc;
}

static int32_t area_ioctl(struct file *f, uint32_t request, virt_t arg) {
    switch (request) {
    case NAMEDAREA_IOC_GPU_PART:
        return gpu_part(f, arg);
    case NAMEDAREA_IOC_FRESH:
        return fresh(f, arg);
    default:
        return KERR_NOTTY;
    }
}

static const struct file_ops area_ops = {
    .open = area_open,
    .ioctl = area_ioctl,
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
    ktext_copy(n->name, l->name, sizeof n->name);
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

/* `drop <name>` drops the area and the port of that name: KERR_NOENT only
 * when there is neither. */
static int drop_both(const struct areapolicy_line *l) {
    int area = drop(l), port = ports_drop(l->name);
    return area == KERR_OK || port == KERR_OK ? KERR_OK : KERR_NOENT;
}

/* One policy line, as /dev/area-policy applies it: for the boot's own lines
 * and the tests. KERR_INVAL for a line that does not parse, KERR_NOSPC when
 * the table is full, KERR_BUSY for a size change of a mapped area. */
static int namedarea_apply(const char *text, uint32_t n) {
    static struct areapolicy_line line; /* 14 KiB: off the stack; under the kernel lock */
    if (areapolicy_parse(text, n, &line) != 0) {
        return KERR_INVAL;
    }
    membership_forget();
    switch (line.op) {
    case AREAPOLICY_PORT:
        return ports_load(&line);
    case AREAPOLICY_DROP:
        return drop_both(&line);
    default:
        return load(&line);
    }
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
