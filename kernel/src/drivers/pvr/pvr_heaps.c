/* pvr_heaps — see pvr_heaps.h. */
#include "drivers/pvr/pvr_heaps.h"

#include "pvr_rogue_heap_config.h"

#define REGION_HEADERS 3u /* a heap of their own only where BRN 63142 is */

struct pvr_heap pvr_heap(const struct pvr_device *core, uint32_t i) {
    static const struct pvr_heap all[PVR_HEAPS] = {
        {ROGUE_GENERAL_HEAP_BASE, ROGUE_GENERAL_HEAP_SIZE, 0, 12},
        {ROGUE_PDSCODEDATA_HEAP_BASE, ROGUE_PDSCODEDATA_HEAP_SIZE, 0, 12},
        {ROGUE_USCCODE_HEAP_BASE, ROGUE_USCCODE_HEAP_SIZE, 0, 12},
        {ROGUE_RGNHDR_HEAP_BASE, ROGUE_RGNHDR_HEAP_SIZE, 0, 12},
        {ROGUE_VISTEST_HEAP_BASE, ROGUE_VISTEST_HEAP_SIZE, 0, 12},
        {ROGUE_TRANSFER_FRAG_HEAP_BASE, ROGUE_TRANSFER_FRAG_HEAP_SIZE, 0, 12},
    };
    struct pvr_heap h = all[i];
    h.size = i == REGION_HEADERS && !core->quirks.has_brn63142 ? 0 : h.size;
    return h;
}

bool pvr_heaps_contain(const struct pvr_device *core, uint64_t at, uint64_t bytes) {
    for (uint32_t i = 0; i < PVR_HEAPS; i++) {
        const struct pvr_heap h = pvr_heap(core, i);
        if (bytes != 0 && at >= h.base && at - h.base < h.size && bytes <= h.size - (at - h.base)) {
            return true;
        }
    }
    return false;
}
