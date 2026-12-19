/* pvr_target — see pvr_target.h. */
#include "kernel/pvr_target.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/errno.h"
#include "drivers/pvr/pvr_gpu.h"
#include "drivers/pvr/pvr_limits.h"
#include "drivers/pvr/pvr_rt_math.h"
#include "kernel/mem.h"
#include "kernel/sched.h"

#define LAYERS_MAX 2048u /* more than the hardware draws at once */

struct data_args {
    uint64_t macrotile_list, macrotile_array, region_headers;
};

struct create_args {
    uint64_t tail_pointers;
    uint32_t tail_bytes, tail_stride;
    uint64_t vertex_heap_table, render_target_cache;
    struct data_args data[2];
    uint32_t lists[2];
    uint32_t width, height, samples, layers;
    uint32_t merge_lower_x, merge_lower_y, merge_scale_x, merge_scale_y, merge_upper_x, merge_upper_y;
    uint32_t region_header_bytes, handle;
};

struct destroy_args {
    uint32_t handle, pad;
};

/* ── what the firmware is told ──────────────────────────────────────────── */

static void copy_words(volatile uint32_t *to, const void *from, uint32_t bytes) {
    for (uint32_t i = 0; i < bytes / sizeof *to; i++) {
        to[i] = ((const uint32_t *)from)[i];
    }
}

static void fill_target(void *cpu, void *self) {
    copy_words(cpu, &((const struct pvr_target *)self)->told, sizeof(struct rogue_fwif_hwrtdata_common));
}

static void fill_data(void *cpu, void *self) {
    copy_words(cpu, &((const struct pvr_target_data *)self)->told, sizeof(struct rogue_fwif_hwrtdata));
}

static int tell_of_target(struct pvr_target *t, const struct create_args *a) {
    struct rogue_fwif_hwrtdata_common *f = &t->told;
    int rc = pvr_rt_math(&pvr_gpu()->core, a->width, a->height, a->samples, f);
    f->isp_merge_lower_x = a->merge_lower_x;
    f->isp_merge_lower_y = a->merge_lower_y;
    f->isp_merge_upper_x = a->merge_upper_x;
    f->isp_merge_upper_y = a->merge_upper_y;
    f->isp_merge_scale_x = a->merge_scale_x;
    f->isp_merge_scale_y = a->merge_scale_y;
    f->tpc_stride = a->tail_stride;
    f->tpc_size = a->tail_bytes;
    f->rgn_header_size = a->region_header_bytes;
    t->firmware.fill = fill_target;
    t->firmware.self = t;
    return rc != KERR_OK ? rc : pvr_fw_object_make(&pvr_gpu()->fw, "pvr_target", sizeof *f, &t->firmware);
}

/* Two words for each layer: which are drawn, and how often painted in part. */
static int make_layers(struct pvr_target_data *d, uint32_t layers) {
    int rc = KERR_OK;
    d->told.rta_ctl.max_rts = (u16)layers;
    for (uint32_t i = 0; layers > 1u && rc == KERR_OK && i < 2u; i++) {
        rc = pvr_fw_object_make(&pvr_gpu()->fw, "pvr_target_layers", layers * (uint32_t)sizeof(uint32_t), &d->layers[i]);
    }
    d->told.rta_ctl.valid_render_targets_fw_addr = d->layers[0].address;
    d->told.rta_ctl.rta_num_partial_renders_fw_addr = d->layers[1].address;
    return rc;
}

static int make_data(struct pvr_target *t, const struct create_args *a, uint32_t i) {
    struct pvr_target_data *d = &t->data[i];
    struct rogue_fwif_hwrtdata *f = &d->told;
    int rc;
    f->hwrt_data_common_fw_addr = t->firmware.address;
    f->freelists_fw_addr[0] = t->lists[0]->firmware.address;
    f->freelists_fw_addr[1] = t->lists[1]->firmware.address;
    f->tail_ptrs_dev_addr = a->tail_pointers;
    f->vheap_table_dev_addr = a->vertex_heap_table;
    f->rtc_dev_addr = a->render_target_cache;
    f->pm_mlist_dev_addr = a->data[i].macrotile_list;
    f->macrotile_array_dev_addr = a->data[i].macrotile_array;
    f->rgn_header_dev_addr = a->data[i].region_headers;
    rc = make_layers(d, a->layers);
    d->firmware.fill = fill_data;
    d->firmware.self = d;
    rc = rc != KERR_OK ? rc : pvr_fw_object_make(&pvr_gpu()->fw, "pvr_target_data", sizeof *f, &d->firmware);
    if (rc == KERR_OK) {
        d->next = t->lists[0]->targets;
        t->lists[0]->targets = d;
    }
    return rc;
}

/* ── their lives ────────────────────────────────────────────────────────── */

static void free_data(struct pvr_target *t, struct pvr_target_data *d) {
    struct pvr_target_data **link = &t->lists[0]->targets;
    while (*link != NULL && *link != d) {
        link = &(*link)->next;
    }
    if (*link != NULL) {
        *link = d->next;
    }
    sync_fence_put(d->sorted);
    sync_fence_put(d->painted);
    pvr_fw_object_free(&pvr_gpu()->fw, &d->firmware);
    pvr_fw_object_free(&pvr_gpu()->fw, &d->layers[1]);
    pvr_fw_object_free(&pvr_gpu()->fw, &d->layers[0]);
}

static void free_target(struct pvr_target *t) {
    for (uint32_t i = 2; t->lists[0] != NULL && i > 0; i--) {
        free_data(t, &t->data[i - 1u]);
    }
    pvr_fw_object_free(&pvr_gpu()->fw, &t->firmware);
    for (uint32_t i = 0; i < 2u; i++) {
        if (t->lists[i] != NULL) {
            pvr_freelist_put(t->lists[i]);
        }
    }
    kfree(t);
}

static int find_lists(struct pvr_target *t, const struct drm_client *c, const struct create_args *a) {
    t->lists[0] = pvr_freelist_get(c, a->lists[0]);
    t->lists[1] = pvr_freelist_get(c, a->lists[1]);
    return t->lists[0] == NULL || t->lists[1] == NULL ||
                   t->lists[0]->current < pvr_limits_of(&pvr_gpu()->core).free_list_min_pages
               ? KERR_INVAL
               : KERR_OK;
}

static int make(const struct drm_client *c, const struct create_args *a, struct pvr_target **out) {
    struct pvr_target *t = a->layers > LAYERS_MAX ? NULL : kzalloc(sizeof *t);
    int rc;
    if (t == NULL) {
        return KERR_NOMEM;
    }
    t->refs = 1;
    t->data[0].target = t->data[1].target = t;
    rc = find_lists(t, c, a);
    rc = rc != KERR_OK ? rc : tell_of_target(t, a);
    rc = rc != KERR_OK ? rc : make_data(t, a, 0);
    rc = rc != KERR_OK ? rc : make_data(t, a, 1);
    if (rc != KERR_OK) {
        free_target(t);
        return rc;
    }
    *out = t;
    return KERR_OK;
}

static void put(struct pvr_target *t) {
    if (--t->refs != 0) {
        return;
    }
    sched_hold(1);
    pvr_gpu_clean_up(ROGUE_FWIF_CLEANUP_HWRTDATA, t->data[1].firmware.address);
    pvr_gpu_clean_up(ROGUE_FWIF_CLEANUP_HWRTDATA, t->data[0].firmware.address);
    free_target(t);
    sched_hold(-1);
}

struct pvr_target_data *pvr_target_get(const struct drm_client *c, uint32_t handle, uint32_t index) {
    struct pvr_target *t = index < 2u ? handles_find(&c->targets, handle) : NULL;
    if (t == NULL) {
        return NULL;
    }
    t->refs++;
    return &t->data[index];
}

void pvr_target_put(struct pvr_target_data *d) {
    put(d->target);
}

void pvr_target_void(struct pvr_target_data *d) {
    for (; d != NULL; d = d->next) {
        volatile struct rogue_fwif_hwrtdata *f = d->firmware.mem.cpu;
        f->state = ROGUE_FWIF_RTDATA_STATE_HWR;
        f->hwrt_data_flags &= ~(u32)HWRTDATA_HAS_LAST_GEOM;
    }
}

/* ── requests ───────────────────────────────────────────────────────────── */

static int32_t create(struct drm_client *c, void *data) {
    struct create_args *a = data;
    struct pvr_target *t = NULL;
    int rc;
    if (!pvr_gpu()->up) {
        return KERR_IO;
    }
    sched_hold(1);
    rc = make(c, a, &t);
    sched_hold(-1);
    if (rc != KERR_OK) {
        return rc;
    }
    a->handle = handles_add(&c->targets, t);
    if (a->handle == 0) {
        put(t);
        return KERR_NOSPC;
    }
    return KERR_OK;
}

static int32_t destroy_one(struct drm_client *c, void *data) {
    const struct destroy_args *a = data;
    struct pvr_target *t = a->pad != 0 ? NULL : handles_remove(&c->targets, a->handle);
    if (t == NULL) {
        return KERR_INVAL;
    }
    put(t);
    return KERR_OK;
}

static bool drop_one(uint32_t handle, void *obj, void *ctx) {
    (void)obj;
    put(handles_remove(ctx, handle));
    return true;
}

void pvr_target_drop_all(struct drm_client *c) {
    (void)handles_each(&c->targets, drop_one, &c->targets);
}

const struct drm_request *pvr_target_request(uint32_t nr) {
    static const struct drm_request create_it = {DRM_IOWR(0x4b, struct create_args), true, create};
    static const struct drm_request destroy_it = {DRM_IOW(0x4c, struct destroy_args), true, destroy_one};
    return nr == 0x4bu ? &create_it : nr == 0x4cu ? &destroy_it : NULL;
}
