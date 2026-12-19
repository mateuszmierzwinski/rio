/* ksyms — see ksyms.h. */
#include "core/ksyms.h"

#include <stddef.h>

bool ksyms_find(const struct ksyms *t, uint64_t address, const char **name, uint32_t *offset) {
    uint32_t low = 0, high = t->count, at;
    if (address < t->base || address - t->base >= t->text_end || t->count == 0) {
        return false;
    }
    at = (uint32_t)(address - t->base);
    while (low < high) { /* the first entry past the address */
        uint32_t mid = low + (high - low) / 2u;
        if (t->entries[mid].at <= at) {
            low = mid + 1u;
        } else {
            high = mid;
        }
    }
    if (low == 0) {
        return false;
    }
    *name = t->names + t->entries[low - 1u].name;
    *offset = at - t->entries[low - 1u].at;
    return true;
}
