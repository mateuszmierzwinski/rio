/* pvr_limits — see pvr_limits.h. */
#include "drivers/pvr/pvr_limits.h"

#include "pvr_rogue_defs.h"
#include "pvr_rogue_fwif_client.h"

#define SHARED_FOR_ALL (256u * 4u) /* dwords of the common store */

/* A feature's value, or what a core without it is taken to have. */
#define VALUE(core, name, otherwise) \
    ((core)->features.has_##name ? (uint32_t)(core)->features.name : (otherwise))

static uint32_t partitions(const struct pvr_device *c) {
    uint32_t x = VALUE(c, tile_size_x, 0), y = VALUE(c, tile_size_y, 0), n = VALUE(c, max_partitions, 0);
    return x == 16 && y == 16 ? x * y * n * VALUE(c, usc_min_output_registers_per_pix, 0) : n * 1024u;
}

static uint32_t region(const struct pvr_device *c) {
    const uint32_t split = 768u * 4u * 4u - SHARED_FOR_ALL;
    uint32_t r = VALUE(c, common_store_size_in_dwords, 512u * 4u * 4u) - SHARED_FOR_ALL - partitions(c);
    return c->quirks.has_brn44079 && split < r ? split : r;
}

static uint32_t coefficients(const struct pvr_device *c, uint32_t phantoms) {
    uint32_t pixels = (VALUE(c, isp_max_tiles_in_flight, 0) + phantoms - 1u) / phantoms * ROGUE_MAX_PIXEL_SHARED_REGISTERS;
    uint32_t more = ROGUE_MAX_VERTEX_SHARED_REGISTERS +
                    (c->enhancements.has_ern38020 ? ROGUE_MAX_COMPUTE_SHARED_REGISTERS : 0u);
    uint32_t pending_shared = c->enhancements.has_ern38748 ? 0u : 2048u;
    uint32_t pending = c->quirks.has_brn48492 && !c->features.has_compute_overlap ? 2048u : 0u;
    return region(c) + pending - (pixels + more + pending_shared);
}

static uint32_t local_memory(const struct pvr_device *c, uint32_t available) {
    if (c->quirks.has_brn48492 && c->features.has_roguexe && !c->features.has_compute_overlap) {
        available -= ROGUE_CSRM_LINE_SIZE_IN_DWORDS * 2u;
    }
    return min(available, (uint32_t)ROGUE_MAX_PER_KERNEL_LOCAL_MEM_SIZE_REGS);
}

struct pvr_limits pvr_limits_of(const struct pvr_device *c) {
    struct pvr_limits l = {.phantoms = ROGUE_REQ_NUM_PHANTOMS(VALUE(c, num_clusters, 1u)),
                           .free_list_min_pages = 50,
                           .free_list_max_pages = ROGUE_PM_MAX_FREELIST_SIZE / ROGUE_PM_PAGE_SIZE,
                           .common_store_region = region(c),
                           .common_store_partitions = partitions(c)};
    if (c->features.has_roguexe) {
        l.free_list_min_pages = c->quirks.has_brn66011 ? 40 : 25;
    }
    l.coefficients = coefficients(c, l.phantoms);
    l.local_memory = local_memory(c, l.coefficients);
    return l;
}
