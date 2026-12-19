/* testdev — see testdev.h. The requests and the layout of a mapping are
 * repeated in tests/userland/chardev/chardev_test.c. */
#include "kernel/testdev.h"

#include <stddef.h>
#include <stdint.h>

#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/kdl.h"
#include "kernel/mem.h"
#include "kernel/testarea.h"
#include "kernel/testirq.h"
#include "kernel/uspace.h"

#define MAILBOX_BYTES 64u
#define OPENS_MAX 4u
#define OWN_PAGE 0u
#define SHARED_PAGE PAGE_SIZE

/* Linux's `_IOR('R', nr, size)`. */
#define TESTDEV_ID 0x80045201u
#define TESTDEV_COUNTS 0x80085202u
#define TESTDEV_DEBUGGER 0x5203u /* `_IO('R', 3)`: enters KDL, as a driver does */

struct mailbox {
    uint32_t id;
    uint32_t bytes;
    uint8_t data[MAILBOX_BYTES];
    phys_t page;
};

#define TESTDEV_HANG 0x5204u /* `_IO('R', 4)`: never returns, with the kernel lock held */

#define TESTDEV_INTERRUPT 0x5205u /* `_IO('R', 5)`: raises the test interrupt */
#define TESTDEV_INTERRUPTS 0x80105206u /* `_IOR('R', 6, struct testirq_counts)` */

/* What TESTDEV_COUNTS answers. */
struct testdev_counts {
    uint32_t open;
    uint32_t released;
};

static struct testdev_counts counts;
static uint32_t next_id = 1;
static phys_t shared_page;

static int32_t test_open(struct file *f) {
    struct mailbox *m;
    if (counts.open == OPENS_MAX) {
        return KERR_BUSY;
    }
    m = kzalloc(sizeof *m);
    if (m == NULL || mem_alloc_zeroed_user_page(&m->page) != KERR_OK) {
        kfree(m);
        return KERR_NOMEM;
    }
    m->id = next_id++;
    f->priv = m;
    counts.open++;
    return KERR_OK;
}

static void test_release(struct file *f) {
    struct mailbox *m = f->priv;
    (void)mem_free_pages(m->page, 1);
    kfree(m);
    counts.open--;
    counts.released++;
}

static int32_t test_read(struct file *f, void *buf, uint32_t n) {
    struct mailbox *m = f->priv;
    uint32_t take = n < m->bytes ? n : m->bytes;
    if (m->bytes == 0) {
        return KERR_AGAIN;
    }
    if (uspace_copy_out((virt_t)(uintptr_t)buf, m->data, take) != KERR_OK) {
        return KERR_FAULT;
    }
    m->bytes = 0;
    chardev_wake(f);
    return (int32_t)take;
}

static int32_t test_write(struct file *f, const void *buf, uint32_t n) {
    struct mailbox *m = f->priv;
    uint32_t take = n < MAILBOX_BYTES ? n : MAILBOX_BYTES;
    if (m->bytes != 0) {
        return KERR_AGAIN;
    }
    if (uspace_copy_in(m->data, (virt_t)(uintptr_t)buf, take) != KERR_OK) {
        return KERR_FAULT;
    }
    m->bytes = take;
    chardev_wake(f);
    return (int32_t)take;
}

static uint32_t test_poll(struct file *f) {
    const struct mailbox *m = f->priv;
    return m->bytes != 0 ? EPOLLIN : EPOLLOUT;
}

static int32_t test_ioctl(struct file *f, uint32_t request, virt_t arg) {
    const struct mailbox *m = f->priv;
    switch (request) {
    case TESTDEV_ID:
        return uspace_copy_out(arg, &m->id, sizeof m->id);
    case TESTDEV_COUNTS:
        return uspace_copy_out(arg, &counts, sizeof counts);
    case TESTDEV_DEBUGGER:
        kdl_enter("testdev");
        return KERR_OK;
    case TESTDEV_INTERRUPT:
        testirq_raise();
        return KERR_OK;
    case TESTDEV_INTERRUPTS: {
        const struct testirq_counts now = testirq_counts();
        return uspace_copy_out(arg, &now, sizeof now);
    }
    case TESTAREA_MAKE:
    case TESTAREA_DO:
        return testarea_ioctl(request, arg);
    case TESTDEV_HANG:
        for (;;) {
            __asm__ volatile("nop");
        }
    default:
        return KERR_NOTTY;
    }
}

static int32_t test_map_page(struct file *f, uint64_t offset, phys_t *phys) {
    const struct mailbox *m = f->priv;
    switch (offset) {
    case OWN_PAGE:
        *phys = m->page;
        return KERR_OK;
    case SHARED_PAGE:
        *phys = shared_page;
        return KERR_OK;
    default:
        return KERR_INVAL;
    }
}

static struct area *test_map_area(struct file *f, uint64_t offset, uint64_t *inside) {
    (void)f;
    return testarea_at(offset, inside);
}

static const struct file_ops test_ops = {
    .read = test_read,
    .write = test_write,
    .poll = test_poll,
    .release = test_release,
    .ioctl = test_ioctl,
    .map_page = test_map_page,
    .map_area = test_map_area,
    .open = test_open,
};

int testdev_install(void) {
    static const struct chardev device = {.path = "/dev/rio-test",
                                          .ops = &test_ops,
                                          .owner = {.mode = 0600u},
                                          .major = 240u, /* Linux's "local/experimental" */
                                          .minor = 0};
    int rc = mem_alloc_zeroed_user_page(&shared_page);
    return rc != KERR_OK ? rc : chardev_register(&device);
}
