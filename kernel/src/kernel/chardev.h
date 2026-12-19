/* chardev — a driver's character devices (plan C0.1).
 *
 * A driver registers a node once and gets everything that makes it one: it
 * opens, stats as a character device with its number (libdrm finds a card by
 * `st_rdev`), lists in /dev, is judged by its owner's bits, and has a name in
 * the object registry.
 *
 * **The life of one open.** `ops->open` is called for each, before there is a
 * descriptor, with `f->priv` holding what the driver registered; a driver
 * that keeps state per open allocates it there and puts it in `f->priv`.
 *   - It succeeded: `ops->release` is called exactly once, when the last
 *     descriptor **and the last mapping** are gone.
 *   - It refused: the file is forgotten and `release` is **not** called.
 *     There is nothing of that open to undo, and the one that holds the
 *     device is another's.
 *
 * Every call is made under the kernel lock and may sleep, except `poll` and
 * `map_page`, which a fault or a poller asks and may not. */
#ifndef MINIKERN_KERNEL_CHARDEV_H
#define MINIKERN_KERNEL_CHARDEV_H

#include <stdbool.h>
#include <stdint.h>

#include "kernel/file.h"
#include "kernel/synthfs.h"

struct chardev {
    const char *path;           /* "/dev/fb0"; kept, not copied */
    const struct file_ops *ops; /* kept */
    void *priv;                 /* what `open` finds in `f->priv` */
    struct device_owner owner;
    uint32_t major; /* Linux's numbers, which programs compare */
    uint32_t minor;
};

/* Makes a device there. KERR_EXIST when the path is taken, KERR_NOMEM when
 * the table is full. */
int chardev_register(const struct chardev *d);

/* Opens the device at `path` as `flags` ask: the new descriptor, or an error;
 * KERR_NXIO when no driver registered that path. */
int chardev_open(const char *path, uint32_t flags);

/* Says that f can be read, written or has an event now: what a poller, or a
 * blocked read of it, waits for. */
void chardev_wake(struct file *f);

#endif
