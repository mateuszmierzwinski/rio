/* pvr_query — see pvr_query.h. */
#include "kernel/pvr_query.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/errno.h"
#include "drivers/pvr/pvr_gpu.h"
#include "drivers/pvr/pvr_limits.h"
#include "kernel/uspace.h"
#include "pvr_rogue_heap_config.h"

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define USER_STRUCT_MAX (1u << 20)

struct pvr_dev_query {
    uint32_t type, size;
    uint64_t pointer;
};

enum { GPU_INFO, RUNTIME_INFO, QUIRKS, ENHANCEMENTS, HEAP_INFO, STATIC_DATA_AREAS };

struct gpu_info {
    uint64_t gpu_id;
    uint32_t num_phantoms, pad;
};

struct runtime_info {
    uint64_t free_list_min_pages, free_list_max_pages;
    uint32_t common_store_alloc_region_size, common_store_partition_space_size;
    uint32_t max_coeffs, cdm_max_local_mem_size_regs;
};

/* Of quirks and of enhancements; `second` is the quirks' count of those that
 * a driver must know, and padding for the others. */
struct number_list {
    uint64_t numbers;
    uint16_t count, second;
    uint32_t pad;
};

struct object_list {
    uint32_t stride, count;
    uint64_t array;
};

struct heap {
    uint64_t base, size;
    uint32_t flags, page_size_log2;
};

struct static_data_area {
    uint16_t usage, heap;
    uint32_t size;
    uint64_t offset;
};

/* ── structures of a size that the program says ─────────────────────────── */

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

/* Every member of a structure that is read is mandatory. */
static int get_object(void *out, uint32_t ours, uint64_t from, uint32_t theirs) {
    int rc = theirs < ours ? KERR_INVAL : theirs > USER_STRUCT_MAX ? KERR_2BIG : KERR_OK;
    rc = rc != KERR_OK ? rc : rest_is_zero(from + ours, theirs - ours);
    return rc != KERR_OK ? rc : uspace_copy_in(out, from, ours) == KERR_OK ? KERR_OK : KERR_FAULT;
}

/* Of one that is written, the first `least` bytes are. */
static int put_object(uint64_t to, uint32_t theirs, const void *in, uint32_t ours, uint32_t least) {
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

/* The answer's own structure, and how much of it was given. */
static int answer_at_least(struct pvr_dev_query *q, const void *in, uint32_t ours, uint32_t least) {
    int rc = put_object(q->pointer, q->size, in, ours, least);
    if (rc == KERR_OK && q->size > ours) {
        q->size = ours;
    }
    return rc;
}

static int answer(struct pvr_dev_query *q, const void *in, uint32_t ours) {
    return answer_at_least(q, in, ours, ours);
}

/* ── the queries ────────────────────────────────────────────────────────── */

static int gpu_info(const struct pvr_gpu *g, struct pvr_dev_query *q) {
    const struct gpu_info info = {.gpu_id = g->bvnc, .num_phantoms = pvr_limits_of(&g->core).phantoms};
    return answer_at_least(q, &info, sizeof info, offsetof(struct gpu_info, pad));
}

static int runtime_info(const struct pvr_gpu *g, struct pvr_dev_query *q) {
    const struct pvr_limits l = pvr_limits_of(&g->core);
    const struct runtime_info info = {.free_list_min_pages = l.free_list_min_pages,
                                      .free_list_max_pages = l.free_list_max_pages,
                                      .common_store_alloc_region_size = l.common_store_region,
                                      .common_store_partition_space_size = l.common_store_partitions,
                                      .max_coeffs = l.coefficients,
                                      .cdm_max_local_mem_size_regs = l.local_memory};
    return answer(q, &info, sizeof info);
}

/* One quirk or enhancement that a program may ask about. */
struct number {
    uint32_t number;
    bool here;
    bool must_know;
};

static int number_list(struct pvr_dev_query *q, const struct number *all, uint32_t n, bool quirks) {
    struct number_list list;
    uint32_t have[8];
    uint16_t count = 0, must = 0;
    int rc = get_object(&list, sizeof list, q->pointer, q->size);
    if (rc != KERR_OK) {
        return rc;
    }
    if (list.pad != 0 || (!quirks && list.second != 0)) {
        return KERR_INVAL;
    }
    for (uint32_t i = 0; i < n; i++) {
        if (all[i].here) {
            have[count++] = all[i].number;
            must += all[i].must_know ? 1u : 0u;
        }
    }
    if (list.numbers != 0) {
        if (list.count < count) {
            return KERR_2BIG;
        }
        if (count != 0 && uspace_copy_out(list.numbers, have, count * sizeof have[0]) != KERR_OK) {
            return KERR_FAULT;
        }
        list.second = quirks ? must : 0;
    }
    list.count = count;
    return answer(q, &list, sizeof list);
}

static int quirks(const struct pvr_gpu *g, struct pvr_dev_query *q) {
    const struct pvr_device_quirks *has = &g->core.quirks;
    const struct number all[] = {{47217, has->has_brn47217, true},
                                 {49927, has->has_brn49927, true},
                                 {62269, has->has_brn62269, true},
                                 {48545, has->has_brn48545, false},
                                 {51764, has->has_brn51764, false}};
    return number_list(q, all, COUNT(all), true);
}

static int enhancements(const struct pvr_gpu *g, struct pvr_dev_query *q) {
    const struct number all[] = {{35421, g->core.enhancements.has_ern35421, false},
                                 {42064, g->core.enhancements.has_ern42064, false}};
    return number_list(q, all, COUNT(all), false);
}

/* A list of `n` objects of `bytes` each. */
static int object_list(struct pvr_dev_query *q, const void *all, uint32_t n, uint32_t bytes, bool empty_is_fine) {
    struct object_list list;
    int rc = get_object(&list, sizeof list, q->pointer, q->size);
    if (rc != KERR_OK) {
        return rc;
    }
    if (list.array == 0) {
        list.count = n;
        list.stride = bytes;
        return answer(q, &list, sizeof list);
    }
    list.count = list.count < n ? list.count : n;
    if (list.stride < bytes && !(empty_is_fine && list.count == 0)) {
        return KERR_INVAL;
    }
    for (uint32_t i = 0; i < list.count; i++) {
        rc = put_object(list.array + (uint64_t)i * list.stride, list.stride, (const uint8_t *)all + i * bytes, bytes,
                        bytes);
        if (rc != KERR_OK) {
            return rc;
        }
    }
    return answer(q, &list, sizeof list);
}

/* The region headers have a heap of their own only where BRN 63142 is. */
static int heap_info(const struct pvr_gpu *g, struct pvr_dev_query *q) {
    const struct heap all[] = {
        {ROGUE_GENERAL_HEAP_BASE, ROGUE_GENERAL_HEAP_SIZE, 0, 12},
        {ROGUE_PDSCODEDATA_HEAP_BASE, ROGUE_PDSCODEDATA_HEAP_SIZE, 0, 12},
        {ROGUE_USCCODE_HEAP_BASE, ROGUE_USCCODE_HEAP_SIZE, 0, 12},
        {ROGUE_RGNHDR_HEAP_BASE, g->core.quirks.has_brn63142 ? ROGUE_RGNHDR_HEAP_SIZE : 0, 0, 12},
        {ROGUE_VISTEST_HEAP_BASE, ROGUE_VISTEST_HEAP_SIZE, 0, 12},
        {ROGUE_TRANSFER_FRAG_HEAP_BASE, ROGUE_TRANSFER_FRAG_HEAP_SIZE, 0, 12},
    };
    return object_list(q, all, COUNT(all), sizeof all[0], true);
}

/* Where programs keep what the firmware wants of them. */
static int static_data_areas(const struct pvr_gpu *g, struct pvr_dev_query *q) {
    enum { END_OF_TILE, FENCE, VERTEX_SYNC, YUV_TABLES };
    enum { GENERAL, PDS, USC };
    static const struct static_data_area all[] = {
        {FENCE, GENERAL, 128, 0},   {YUV_TABLES, GENERAL, 1024, 128}, {VERTEX_SYNC, PDS, 128, 0},
        {END_OF_TILE, PDS, 128, 128}, {VERTEX_SYNC, USC, 128, 0},
    };
    (void)g;
    return object_list(q, all, COUNT(all), sizeof all[0], false);
}

static const struct {
    int (*ask)(const struct pvr_gpu *g, struct pvr_dev_query *q);
    uint32_t bytes; /* of the structure, for who asks without one */
} queries[] = {
    [GPU_INFO] = {gpu_info, sizeof(struct gpu_info)},
    [RUNTIME_INFO] = {runtime_info, sizeof(struct runtime_info)},
    [QUIRKS] = {quirks, sizeof(struct number_list)},
    [ENHANCEMENTS] = {enhancements, sizeof(struct number_list)},
    [HEAP_INFO] = {heap_info, sizeof(struct object_list)},
    [STATIC_DATA_AREAS] = {static_data_areas, sizeof(struct object_list)},
};

static int32_t dev_query(struct drm_client *c, void *data) {
    struct pvr_dev_query *q = data;
    const struct pvr_gpu *g = pvr_gpu();
    (void)c;
    if (!g->up) {
        return KERR_IO; /* Linux's answer once the device is gone */
    }
    if (q->type >= COUNT(queries)) {
        return KERR_INVAL;
    }
    if (q->pointer == 0) {
        q->size = queries[q->type].bytes;
        return KERR_OK;
    }
    return queries[q->type].ask(g, q);
}

const struct drm_request *pvr_query_request(uint32_t nr) {
    static const struct drm_request query = {DRM_IOWR(0x40, struct pvr_dev_query), true, dev_query};
    return nr == 0x40u ? &query : NULL;
}
