/* areafile — see areafile.h. */
#include "kernel/areafile.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "core/errno.h"

#define MAPPINGS_MAX 200u /* core/pmm.h counts 255 holders; `fork` adds its own */

static int32_t area_map_page(struct file *f, uint64_t offset, phys_t *phys) {
    struct area *a = f->priv;
    int rc = offset % AREA_PAGE != 0 ? KERR_INVAL : area_page(a, offset, phys);
    if (rc == KERR_OK && a->cache == AREA_UNCACHED) {
        *phys = mmu_uncached(*phys);
    }
    return rc;
}

static void area_release(struct file *f) {
    struct area *a = f->priv;
    a->mapped--;
    area_put(a);
}

static const struct file_ops area_ops = {
    .kind = "anon_inode:[area]",
    .release = area_release,
    .map_page = area_map_page,
};

int areafile_new(struct area *a, struct file **out) {
    if (a->mapped >= MAPPINGS_MAX) {
        return KERR_NOSPC;
    }
    *out = file_new(&area_ops, a, O_RDWR);
    if (*out == NULL) {
        return KERR_NOMEM;
    }
    area_get(a);
    a->mapped++;
    return KERR_OK;
}

struct area *areafile_of(const struct file *f) {
    return f != NULL && f->ops == &area_ops ? f->priv : NULL;
}
