/* pvr_freelist — see pvr_freelist.h. */
#include "kernel/pvr_freelist.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/console.h"
#include "core/errno.h"
#include "drivers/pvr/pvr_gpu.h"
#include "kernel/areas.h"
#include "kernel/mem.h"
#include "kernel/pvr_bo.h"
#include "kernel/pvr_sched.h"
#include "kernel/pvr_target.h"
#include "kernel/pvr_vmctx.h"
#include "kernel/sched.h"
#include "pvr_rogue_defs.h"

#define ENTRY 4u       /* bytes */
#define IN_FOURS 3u    /* the hardware reads entries 16 bytes at a time */
#define ASKED_MAX 64u  /* twice what the firmware's ring holds */

struct create_args {
    uint64_t at;
    uint32_t initial, most, grow, threshold;
    uint32_t vm, handle;
};

struct destroy_args {
    uint32_t handle, pad;
};

/* One growth: its pages. */
struct pvr_pages {
    struct dma_mem mem;
    uint32_t count;
    struct pvr_pages *next; /* the one after it */
};

static struct pvr_freelist *all;

/* ── pages ──────────────────────────────────────────────────────────────── */

/* Enters n pages before those that are there: a list is filled from its end. */
static void enter(struct pvr_freelist *l, const struct pvr_pages *p) {
    uint32_t first = (l->most - l->current - p->count) & ~IN_FOURS;
    for (uint32_t i = 0; i < p->count; i++) {
        phys_t phys = dma_address(&p->mem, (uint64_t)i * AREA_PAGE);
        ((volatile uint32_t *)l->entries)[first + i] = (uint32_t)(phys / AREA_PAGE);
    }
    l->current += p->count;
    dma_publish();
}

/* Enters all pages that there are, the oldest first, as if the GPU had never
 * taken one: it changes the entries as it goes. */
static void enter_all(struct pvr_freelist *l) {
    l->current = 0;
    for (const struct pvr_pages *p = l->pages; p != NULL; p = p->next) {
        enter(l, p);
    }
    l->current -= l->ready;
}

/* Of what a list has, what is kept back, so that the firmware can go on with it
 * while it asks for more. */
static uint32_t kept_back(const struct pvr_freelist *l, uint32_t pages) {
    uint32_t n = (uint32_t)((uint64_t)pages * l->threshold / 100u);
    return (n < l->grow ? n : l->grow) & ~IN_FOURS;
}

/* Sleeps while it takes the memory, and then enters it at once. */
static int grow(struct pvr_freelist *l, uint32_t count) {
    const struct dma_request want = {.name = "pvr_parameter_pages", .bytes = (uint64_t)count * AREA_PAGE};
    struct pvr_pages **link = &l->pages, *p = (count & IN_FOURS) != 0 ? NULL : kzalloc(sizeof *p);
    int rc = p == NULL ? KERR_NOMEM : dma_alloc(&want, &p->mem);
    if (rc == KERR_OK && count > l->most - l->current) {
        dma_free(&p->mem);
        rc = KERR_NOSPC;
    }
    if (rc != KERR_OK) {
        kfree(p);
        return rc;
    }
    p->count = count;
    while (*link != NULL) {
        link = &(*link)->next;
    }
    *link = p;
    enter(l, p);
    l->ready = kept_back(l, l->current);
    l->current -= l->ready;
    return KERR_OK;
}

/* ── their lives ────────────────────────────────────────────────────────── */

/* At first, of the pages that it will have at once; after a crash, of all that
 * it has come to. */
static void tell_the_firmware(void *cpu, void *self) {
    struct rogue_fwif_freelist *f = cpu;
    struct pvr_freelist *l = self;
    uint32_t ready = l->pages == NULL ? kept_back(l, l->initial) : l->ready;
    enter_all(l);
    f->max_pages = l->most;
    f->current_pages = l->pages == NULL ? l->initial - ready : l->current;
    f->grow_pages = l->grow;
    f->ready_pages = ready;
    f->freelist_id = l->id;
    f->current_stack_top = f->current_pages - 1u;
    f->freelist_dev_addr = l->at;
    f->current_dev_addr = (l->at + (uint64_t)(l->most - f->current_pages) * ENTRY) &
                          ~((uint64_t)ROGUE_BIF_PM_FREELIST_BASE_ADDR_ALIGNSIZE - 1u);
}

static bool sizes_ok(const struct create_args *a) {
    return a->threshold <= 100u && a->most != 0 && a->initial <= a->most && a->grow <= a->most &&
           (a->initial < a->most) == (a->grow != 0) && ((a->initial | a->most | a->grow) & IN_FOURS) == 0;
}

/* The buffer behind the list's address: one that only the GPU may touch. */
static int find_the_buffer(struct pvr_freelist *l, const struct pvr_vmctx *v) {
    const struct pvr_region *r = pvr_vm_region(&v->vm, l->at);
    uint64_t inside = r == NULL ? 0 : l->at - r->at;
    void *cpu = NULL;
    int rc;
    if (r == NULL || (r->flags & PVR_PAGE_PM_PROTECT) == 0 || l->at % 16u != 0 ||
        r->bytes - inside < (uint64_t)l->most * ENTRY) {
        return KERR_INVAL;
    }
    rc = area_map_kernel(r->area, &cpu);
    if (rc != KERR_OK) {
        return rc;
    }
    area_get(r->area);
    l->area = r->area;
    l->entries = (uint32_t *)((uint8_t *)cpu + r->offset + inside);
    return KERR_OK;
}

static void free_list(struct pvr_freelist *l) {
    pvr_fw_object_free(&pvr_gpu()->fw, &l->firmware);
    while (l->pages != NULL) {
        struct pvr_pages *p = l->pages;
        l->pages = p->next;
        dma_free(&p->mem);
        kfree(p);
    }
    if (l->area != NULL) {
        area_put(l->area);
    }
    kfree(l);
    pvr_gpu_put();
}

static int fill_in(struct pvr_freelist *l, const struct drm_client *c, const struct create_args *a) {
    struct pvr_vmctx *v = pvr_vmctx_get(c, a->vm);
    int rc;
    l->at = a->at;
    l->initial = a->initial;
    l->most = a->most;
    l->grow = a->grow;
    l->threshold = a->threshold;
    if (v == NULL) {
        return KERR_INVAL;
    }
    rc = find_the_buffer(l, v);
    pvr_vmctx_put(v);
    l->firmware.fill = tell_the_firmware;
    l->firmware.self = l;
    rc = rc != KERR_OK ? rc
                       : pvr_fw_object_make(&pvr_gpu()->fw, "pvr_free_list", sizeof(struct rogue_fwif_freelist),
                                            &l->firmware);
    return rc != KERR_OK ? rc : grow(l, l->initial);
}

static int make(const struct drm_client *c, const struct create_args *a, struct pvr_freelist **out) {
    static uint32_t ids;
    struct pvr_freelist *l = sizes_ok(a) ? kzalloc(sizeof *l) : NULL;
    int rc = l != NULL ? pvr_gpu_get() : sizes_ok(a) ? KERR_NOMEM : KERR_INVAL;
    if (rc != KERR_OK) {
        kfree(l);
        return rc;
    }
    l->id = ++ids;
    l->refs = 1;
    rc = fill_in(l, c, a);
    if (rc != KERR_OK) {
        free_list(l);
        return rc;
    }
    l->next = all;
    all = l;
    *out = l;
    return KERR_OK;
}

static void destroy(struct pvr_freelist *l) {
    struct pvr_freelist **link = &all;
    sched_hold(1);
    while (*link != l) {
        link = &(*link)->next;
    }
    *link = l->next;
    pvr_gpu_clean_up(ROGUE_FWIF_CLEANUP_FREELIST, l->firmware.address);
    free_list(l);
    sched_hold(-1);
}

struct pvr_freelist *pvr_freelist_get(const struct drm_client *c, uint32_t handle) {
    struct pvr_freelist *l = handles_find(&c->freelists, handle);
    if (l != NULL) {
        l->refs++;
    }
    return l;
}

void pvr_freelist_put(struct pvr_freelist *l) {
    if (--l->refs == 0) {
        destroy(l);
    }
}

/* ── requests ───────────────────────────────────────────────────────────── */

static int32_t create(struct drm_client *c, void *data) {
    struct create_args *a = data;
    struct pvr_freelist *l = NULL;
    int rc;
    sched_hold(1);
    rc = make(c, a, &l);
    sched_hold(-1);
    if (rc != KERR_OK) {
        return rc;
    }
    a->handle = handles_add(&c->freelists, l);
    if (a->handle == 0) {
        pvr_freelist_put(l);
        return KERR_NOSPC;
    }
    return KERR_OK;
}

static int32_t destroy_one(struct drm_client *c, void *data) {
    const struct destroy_args *a = data;
    struct pvr_freelist *l = a->pad != 0 ? NULL : handles_remove(&c->freelists, a->handle);
    if (l == NULL) {
        return KERR_INVAL;
    }
    pvr_freelist_put(l);
    return KERR_OK;
}

static bool drop_one(uint32_t handle, void *obj, void *ctx) {
    (void)obj;
    pvr_freelist_put(handles_remove(ctx, handle));
    return true;
}

void pvr_freelist_drop_all(struct drm_client *c) {
    (void)handles_each(&c->freelists, drop_one, &c->freelists);
}

const struct drm_request *pvr_freelist_request(uint32_t nr) {
    static const struct drm_request create_it = {DRM_IOWR(0x49, struct create_args), true, create};
    static const struct drm_request destroy_it = {DRM_IOW(0x4a, struct destroy_args), true, destroy_one};
    return nr == 0x49u ? &create_it : nr == 0x4au ? &destroy_it : NULL;
}

/* ── the firmware's ─────────────────────────────────────────────────────── */

static struct rogue_fwif_fwccb_cmd asked[ASKED_MAX];
static uint32_t asked_in, asked_out; /* go round; equal: none */

void pvr_freelist_asked(const struct rogue_fwif_fwccb_cmd *cmd) {
    if (asked_in - asked_out == ASKED_MAX) {
        kprintf("pvr: the firmware asks for more than can be kept\n");
        return;
    }
    asked[asked_in++ % ASKED_MAX] = *cmd;
    pvr_sched_look_again();
}

static struct pvr_freelist *by_id(uint32_t id) {
    struct pvr_freelist *l = all;
    while (l != NULL && l->id != id) {
        l = l->next;
    }
    return l;
}

/* What was kept back is in use now; as much again is added, if there is. */
static void let_grow(uint32_t id) {
    struct rogue_fwif_kccb_cmd answer = {.cmd_type = ROGUE_FWIF_KCCB_CMD_FREELIST_GROW_UPDATE};
    struct rogue_fwif_freelist_gs_data *d = &answer.cmd_data.free_list_gs_data;
    struct pvr_freelist *l = by_id(id);
    uint32_t slot;
    if (l == NULL) {
        kprintf("pvr: the firmware asks for pages for list %u, which is none\n", id);
        return;
    }
    l->refs++;
    l->current += l->ready;
    l->ready = 0;
    d->delta_pages = grow(l, l->grow) == KERR_OK ? l->grow : 0;
    d->new_pages = l->current + l->ready;
    d->ready_pages = l->ready;
    d->freelist_fw_addr = l->firmware.address;
    (void)pvr_cmd_send(&pvr_gpu()->cmd, &answer, &slot);
    pvr_freelist_put(l);
}

/* After a hang nobody knows which pages the hardware had taken: the list is as
 * it was before, and the pictures that were being made of it are void. */
static void fill_anew(uint32_t id) {
    struct pvr_freelist *l = by_id(id);
    volatile struct rogue_fwif_freelist *f;
    if (l == NULL) {
        return;
    }
    enter_all(l);
    f = l->firmware.mem.cpu;
    f->current_stack_top = f->current_pages - 1u;
    f->allocated_page_count = 0;
    f->allocated_mmu_page_count = 0;
    pvr_target_void(l->targets);
    dma_publish();
}

static void fill_all_anew(const struct rogue_fwif_fwccb_cmd_freelists_reconstruction_data *r) {
    struct rogue_fwif_kccb_cmd answer = {.cmd_type = ROGUE_FWIF_KCCB_CMD_FREELISTS_RECONSTRUCTION_UPDATE};
    struct rogue_fwif_freelists_reconstruction_data *d = &answer.cmd_data.free_lists_reconstruction_data;
    uint32_t slot;
    d->freelist_count = r->freelist_count < ROGUE_FWIF_MAX_FREELISTS_TO_RECONSTRUCT
                            ? r->freelist_count
                            : ROGUE_FWIF_MAX_FREELISTS_TO_RECONSTRUCT;
    for (uint32_t i = 0; i < d->freelist_count; i++) {
        d->freelist_ids[i] = r->freelist_ids[i];
        fill_anew(r->freelist_ids[i]);
    }
    (void)pvr_cmd_send(&pvr_gpu()->cmd, &answer, &slot);
}

void pvr_freelist_serve(void) {
    while (asked_in != asked_out) {
        const struct rogue_fwif_fwccb_cmd cmd = asked[asked_out++ % ASKED_MAX];
        if (cmd.cmd_type == ROGUE_FWIF_FWCCB_CMD_FREELIST_GROW) {
            let_grow(cmd.cmd_data.cmd_free_list_gs.freelist_id);
        } else {
            fill_all_anew(&cmd.cmd_data.cmd_freelists_reconstruction);
        }
    }
}
