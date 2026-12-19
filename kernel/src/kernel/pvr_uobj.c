/* pvr_uobj — see pvr_uobj.h. */
#include "kernel/pvr_uobj.h"

#include <stddef.h>

#include "core/errno.h"
#include "kernel/mem.h"
#include "kernel/uspace.h"

#define USER_STRUCT_MAX (1u << 20)

/* What a longer one of the program's has beyond ours must be zero: it asks for
 * something that is not known here. */
static int rest_is_zero(uint64_t from, uint32_t bytes) {
    uint8_t some[256];
    for (uint32_t done = 0, n; done < bytes; done += n) {
        n = bytes - done < sizeof some ? bytes - done : (uint32_t)sizeof some;
        if (uspace_copy_in(some, from + done, n) != KERR_OK) {
            return KERR_FAULT;
        }
        for (uint32_t i = 0; i < n; i++) {
            if (some[i] != 0) {
                return KERR_2BIG;
            }
        }
    }
    return KERR_OK;
}

int pvr_uobj_get(void *out, uint32_t ours, uint32_t least, uint64_t from, uint32_t theirs) {
    uint32_t common = theirs < ours ? theirs : ours;
    int rc = theirs < least ? KERR_INVAL : theirs > USER_STRUCT_MAX ? KERR_2BIG : KERR_OK;
    rc = rc != KERR_OK ? rc : rest_is_zero(from + common, theirs - common);
    if (rc != KERR_OK) {
        return rc;
    }
    for (uint32_t i = common; i < ours; i++) {
        ((uint8_t *)out)[i] = 0;
    }
    return uspace_copy_in(out, from, common) == KERR_OK ? KERR_OK : KERR_FAULT;
}

int pvr_uobj_put(uint64_t to, uint32_t theirs, const void *in, uint32_t ours, uint32_t least) {
    static const uint8_t zeroes[256];
    if (theirs < least) {
        return KERR_INVAL;
    }
    if (uspace_copy_out(to, in, theirs < ours ? theirs : ours) != KERR_OK) {
        return KERR_FAULT;
    }
    if (theirs > USER_STRUCT_MAX) {
        return KERR_2BIG;
    }
    for (uint32_t done = ours, n; done < theirs; done += n) {
        n = theirs - done < sizeof zeroes ? theirs - done : (uint32_t)sizeof zeroes;
        if (uspace_copy_out(to + done, zeroes, n) != KERR_OK) {
            return KERR_FAULT;
        }
    }
    return KERR_OK;
}

int pvr_uobj_get_list(void **out, const struct pvr_uobj_list *list, uint32_t ours, uint32_t least, uint32_t most) {
    uint8_t *all;
    int rc = KERR_OK;
    *out = NULL;
    if (list->stride < least) {
        return KERR_INVAL;
    }
    if (list->count == 0) {
        return KERR_OK;
    }
    all = list->count > most ? NULL : kmalloc(list->count * ours);
    if (all == NULL) {
        return KERR_NOMEM;
    }
    for (uint32_t i = 0; rc == KERR_OK && i < list->count; i++) {
        rc = pvr_uobj_get(all + i * ours, ours, least, list->array + (uint64_t)i * list->stride, list->stride);
    }
    if (rc != KERR_OK) {
        kfree(all);
        return rc;
    }
    *out = all;
    return KERR_OK;
}

int pvr_uobj_copy(void **out, uint64_t from, uint32_t bytes) {
    void *copy = bytes > USER_STRUCT_MAX ? NULL : kmalloc(bytes);
    if (copy == NULL) {
        return KERR_NOMEM;
    }
    if (uspace_copy_in(copy, from, bytes) != KERR_OK) {
        kfree(copy);
        return KERR_FAULT;
    }
    *out = copy;
    return KERR_OK;
}
