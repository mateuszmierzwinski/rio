/* dmamem — see dmamem.h. */
#include "kernel/dmamem.h"

#include <stddef.h>

#include "core/errno.h"
#include "kernel/areas.h"

int dma_alloc(const struct dma_request *want, struct dma_mem *out) {
    const struct area_request area = {.name = want->name,
                                      .bytes = want->bytes,
                                      .lock = want->one_run ? AREA_CONTIGUOUS : AREA_FULL_LOCK,
                                      .cache = want->snoops ? AREA_CACHED : AREA_UNCACHED};
    struct dma_mem m = {0};
    int rc = area_create(&area, &m.area);
    *out = (struct dma_mem){0};
    if (rc != KERR_OK) {
        return rc;
    }
    rc = area_map_kernel(m.area, &m.cpu);
    if (rc != KERR_OK) {
        (void)area_delete(m.area);
        return rc;
    }
    m.bytes = (uint64_t)m.area->pages * AREA_PAGE;
    *out = m;
    return KERR_OK;
}

void dma_free(struct dma_mem *m) {
    if (m->area != NULL) {
        (void)area_delete(m->area);
    }
    *m = (struct dma_mem){0};
}

phys_t dma_address(const struct dma_mem *m, uint64_t offset) {
    phys_t phys = 0;
    uint64_t run = 0;
    return m->area != NULL && area_phys(m->area, offset, &phys, &run) == KERR_OK ? phys : 0;
}
