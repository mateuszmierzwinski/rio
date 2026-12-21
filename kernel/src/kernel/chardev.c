/* chardev — see chardev.h. */
#include "kernel/chardev.h"

#include <stddef.h>

#include "core/errno.h"
#include "core/kobject.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"

/* One per piece of hardware with a node: the framebuffer, the watchdog, up
 * to seven I2C buses, SPI and PWM, the GPU's two, and room. */
#define CHARDEVS_MAX 64u /* the drivers' and up to 16 named areas (X1.4) */

static struct chardev devices[CHARDEVS_MAX];
static struct kobject names[CHARDEVS_MAX];
static uint32_t count;

static bool same(const char *a, const char *b) {
    while (*a != '\0' && *a == *b) {
        a++;
        b++;
    }
    return *a == *b;
}

static const struct chardev *device_at(const char *path) {
    for (uint32_t i = 0; i < count; i++) {
        if (same(path, devices[i].path)) {
            return &devices[i];
        }
    }
    return NULL;
}

int chardev_register(const struct chardev *d) {
    int rc;
    if (device_at(d->path) != NULL) {
        return KERR_EXIST;
    }
    if (count == CHARDEVS_MAX) {
        return KERR_NOMEM;
    }
    rc = synthfs_add_device(d->path, &d->owner, synthfs_device_number(d->major, d->minor));
    if (rc != KERR_OK) {
        return rc;
    }
    (void)kobject_register(&names[count], KOBJ_DEVICE, 0, d->path);
    devices[count++] = *d;
    return KERR_OK;
}

/* What an open with `flags` asks of a node's permission bits. */
static uint32_t access_wanted(uint32_t flags) {
    uint32_t mode = flags & O_ACCMODE;
    return (mode != O_WRONLY ? PERM_READ : 0u) | (mode != O_RDONLY ? PERM_WRITE : 0u);
}

int chardev_open(const char *path, uint32_t flags) {
    const struct chardev *d = device_at(path);
    struct file *f;
    int32_t rc;
    if (d == NULL) {
        return KERR_NXIO;
    }
    if (!uspace_may_access(d->owner.uid, d->owner.gid, d->owner.mode, access_wanted(flags))) {
        return KERR_ACCES;
    }
    f = file_new(d->ops, d->priv, flags);
    if (f == NULL) {
        return KERR_NOMEM;
    }
    rc = d->ops->open != NULL ? d->ops->open(f) : KERR_OK;
    if (rc != KERR_OK) {
        file_discard(f);
        return rc;
    }
    return fd_install(f); /* which releases it when there is no descriptor left */
}

void chardev_wake(struct file *f) {
    file_readiness_changed(f);
    (void)sched_futex_wake(SCHED_POLLER_KEY, 64u);
}
