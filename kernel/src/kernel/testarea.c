/* testarea — see testarea.h. */
#include "kernel/testarea.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "core/console.h"
#include "core/errno.h"
#include "drivers/dmac_jh7110.h"
#include "kernel/areas.h"
#include "kernel/dmamem.h"
#include "kernel/uspace.h"

#define ID_SHIFT 30u /* an area is 1 GiB at most */

static int32_t make(struct testarea_make *m) {
    const struct uproc *me = uspace_current();
    const struct area_request want = {.name = "test_area",
                                      .bytes = m->bytes,
                                      .lock = (enum area_lock)m->lock,
                                      .cache = (enum area_cache)m->cache,
                                      .owner = me->pid};
    struct area *a = NULL;
    int rc = area_create(&want, &a);
    m->id = rc == KERR_OK ? a->object.id : 0;
    m->real = areas_uncached_is_real() ? 1u : 0u;
    return rc;
}

/* The device's way to a word of the area: mapped for the moment as a driver
 * maps registers. One page is enough, as it stays mapped for the next word. */
static volatile uint64_t *device_word(const struct area *a, uint64_t offset) {
    static phys_t page = 1; /* none */
    static volatile uint8_t *at;
    phys_t phys = 0;
    uint64_t run = 0;
    if (area_phys(a, offset, &phys, &run) != KERR_OK) {
        return NULL;
    }
    if ((phys & ~(phys_t)(AREA_PAGE - 1u)) != page) {
        page = phys & ~(phys_t)(AREA_PAGE - 1u);
        at = mmu_device_at(mmu_uncached(page));
        at = at != NULL ? at : mmu_map_device(mmu_uncached(page), AREA_PAGE);
    }
    return at == NULL ? NULL : (volatile uint64_t *)(at + (phys & (AREA_PAGE - 1u)));
}

static int32_t word(struct area *a, struct testarea_do *d) {
    volatile uint64_t *at = NULL;
    void *base = NULL;
    bool device = d->op == TESTAREA_DEVICE_READ || d->op == TESTAREA_DEVICE_WRITE;
    if (d->offset % 8u != 0 || d->offset >= (uint64_t)a->pages * AREA_PAGE) {
        return KERR_INVAL;
    }
    if (device) {
        at = device_word(a, d->offset);
    } else if (area_map_kernel(a, &base) == KERR_OK) {
        at = (volatile uint64_t *)((uint8_t *)base + d->offset);
    }
    if (at == NULL) {
        return KERR_NOMEM;
    }
    if (d->op == TESTAREA_KERNEL_WRITE || d->op == TESTAREA_DEVICE_WRITE) {
        *at = d->value;
    }
    __asm__ volatile("fence iorw, iorw" : : : "memory");
    d->value = *at;
    return KERR_OK;
}

static uint64_t runs_of(const struct area *a) {
    phys_t phys = 0;
    uint64_t run = 0, n = 0;
    for (uint64_t at = 0; area_phys(a, at, &phys, &run) == KERR_OK; at += run) {
        n++;
    }
    return n;
}

/* Both areas are held on for good when a copy did not end: the controller may
 * still write. */
static int32_t dma_copy(struct area *from, const struct testarea_do *d) {
    struct area *to = area_find((uint32_t)d->value);
    phys_t source = 0, target = 0;
    uint64_t run = 0;
    int rc;
    if (to == NULL || d->offset % AREA_PAGE != 0 ||
        area_phys(from, d->offset, &source, &run) != KERR_OK ||
        area_phys(to, d->offset, &target, &run) != KERR_OK) {
        return KERR_INVAL;
    }
    rc = dmac_copy(target, source, AREA_PAGE);
    if (rc == KERR_TIMEDOUT) {
        area_get(from);
        area_get(to);
    }
    return rc;
}

static struct fdt tree; /* the blob stays (kernel/mem.c) */
static bool tried;

void testarea_set_tree(const struct fdt *fdt) {
    tree = *fdt;
}

static void find_the_dmac(void) {
    if (!tried) {
        tried = true;
        kprintf("testarea: dma controller rc %d\n", dmac_init(&tree));
    }
}

/* The word at the end is written by the kernel, for the device to find. */
static int32_t driver_memory(struct testarea_do *d) {
    static struct dma_mem mem;
    const struct dma_request want = {.name = "test_dma", .bytes = d->value, .one_run = d->offset == 1u};
    int rc;
    dma_free(&mem);
    d->id = 0;
    if (d->value == 0) {
        return KERR_OK;
    }
    rc = dma_alloc(&want, &mem);
    if (rc != KERR_OK) {
        return rc;
    }
    ((volatile uint64_t *)mem.cpu)[mem.bytes / 8u - 1u] = dma_address(&mem, mem.bytes - 8u);
    dma_publish();
    d->id = mem.area->object.id;
    return KERR_OK;
}

static int32_t act(struct area *a, struct testarea_do *d) {
    switch (d->op) {
    case TESTAREA_DELETE:
        return area_delete(a);
    case TESTAREA_HOLD:
        area_get(a);
        return KERR_OK;
    case TESTAREA_LET_GO:
        area_put(a);
        return KERR_OK;
    case TESTAREA_FOR_DEVICE:
        area_sync_for_device(a, d->offset, d->value);
        return KERR_OK;
    case TESTAREA_FOR_CPU:
        area_sync_for_cpu(a, d->offset, d->value);
        return KERR_OK;
    case TESTAREA_RUNS:
        d->value = runs_of(a);
        return KERR_OK;
    case TESTAREA_DMA:
        find_the_dmac();
        return dma_copy(a, d);
    default:
        return d->op <= TESTAREA_DEVICE_WRITE ? word(a, d) : KERR_INVAL;
    }
}

int32_t testarea_ioctl(uint32_t request, virt_t arg) {
    union {
        struct testarea_make make;
        struct testarea_do act;
    } data;
    uint32_t size = request == TESTAREA_MAKE ? sizeof data.make : sizeof data.act;
    struct area *a;
    int32_t rc;
    if (uspace_copy_in(&data, arg, size) != KERR_OK) {
        return KERR_FAULT;
    }
    if (request == TESTAREA_MAKE) {
        rc = make(&data.make);
    } else if (data.act.op == TESTAREA_DRIVER_MEMORY) {
        rc = driver_memory(&data.act);
    } else {
        a = area_find(data.act.id);
        rc = a == NULL ? KERR_NOENT : act(a, &data.act);
    }
    return uspace_copy_out(arg, &data, size) == KERR_OK ? rc : KERR_FAULT;
}

struct area *testarea_at(uint64_t offset, uint64_t *inside) {
    *inside = offset & ((1ull << ID_SHIFT) - 1u);
    return area_find((uint32_t)(offset >> ID_SHIFT));
}
