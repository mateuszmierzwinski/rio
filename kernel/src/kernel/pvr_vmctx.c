/* pvr_vmctx — see pvr_vmctx.h. */
#include "kernel/pvr_vmctx.h"

#include <stddef.h>

#include "core/console.h"
#include "core/errno.h"
#include "core/kdl_cmd.h"
#include "core/kdl_io.h"
#include "drivers/pvr/pvr_gpu.h"
#include "drivers/pvr/pvr_heaps.h"
#include "kernel/mem.h"
#include "kernel/pvr_bo.h"
#include "kernel/pvr_tables.h"
#include "kernel/sched.h"
#include "lib/kfmt.h"

struct handle_args {
    uint32_t handle, pad;
};

struct map_args {
    uint32_t vm, flags;
    uint64_t at;
    uint32_t buffer, pad;
    uint64_t offset, bytes;
};

struct unmap_args {
    uint32_t vm, pad;
    uint64_t at, bytes;
};

static struct pvr_vmctx *all;

/* ── their lives ────────────────────────────────────────────────────────── */

static void tell_the_firmware(void *cpu, void *self) {
    struct rogue_fwif_fwmemcontext *f = cpu;
    const struct pvr_vmctx *v = self;
    f->pc_dev_paddr = pvr_mmu_root(&v->vm.mmu);
    f->page_cat_base_reg_set = ROGUE_FW_BIF_INVALID_PCSET;
}

static int make(struct pvr_vmctx **out) {
    static uint32_t ids;
    struct pvr_vmctx *v = kzalloc(sizeof *v);
    int rc = v == NULL ? KERR_NOMEM : pvr_vm_init(&v->vm, pvr_tables());
    if (rc != KERR_OK) {
        kfree(v);
        return rc;
    }
    v->firmware.fill = tell_the_firmware;
    v->firmware.self = v;
    rc = pvr_fw_object_make(&pvr_gpu()->fw, "pvr_memory_context", sizeof(struct rogue_fwif_fwmemcontext),
                            &v->firmware);
    if (rc != KERR_OK) {
        pvr_vm_fini(&v->vm);
        kfree(v);
        return rc;
    }
    v->id = ++ids;
    v->refs = 1;
    v->next = all;
    all = v;
    *out = v;
    return KERR_OK;
}

/* Nobody can name it any more. Held, so that a program killed while the GPU is
 * told does not leave it half gone. */
static void destroy(struct pvr_vmctx *v) {
    struct pvr_vmctx **link = &all;
    sched_hold(1);
    while (*link != v) {
        link = &(*link)->next;
    }
    *link = v->next;
    pvr_gpu_forget_tables();
    pvr_fw_object_free(&pvr_gpu()->fw, &v->firmware);
    pvr_vm_fini(&v->vm);
    kfree(v);
    pvr_gpu_put();
    sched_hold(-1);
}

struct pvr_vmctx *pvr_vmctx_get(const struct drm_client *c, uint32_t handle) {
    struct pvr_vmctx *v = handles_find(&c->vms, handle);
    if (v != NULL) {
        v->refs++;
    }
    return v;
}

void pvr_vmctx_put(struct pvr_vmctx *v) {
    if (--v->refs == 0) {
        destroy(v);
    }
}

/* ── requests ───────────────────────────────────────────────────────────── */

static int32_t create(struct drm_client *c, void *data) {
    struct handle_args *a = data;
    struct pvr_vmctx *v = NULL;
    int rc = pvr_gpu_get();
    if (rc != KERR_OK) {
        return rc;
    }
    rc = a->pad != 0 ? KERR_INVAL : make(&v);
    if (rc != KERR_OK) {
        pvr_gpu_put();
        return rc;
    }
    a->handle = handles_add(&c->vms, v);
    if (a->handle == 0) {
        pvr_vmctx_put(v);
        return KERR_NOSPC;
    }
    return KERR_OK;
}

static int32_t destroy_one(struct drm_client *c, void *data) {
    const struct handle_args *a = data;
    struct pvr_vmctx *v = a->pad != 0 ? NULL : handles_remove(&c->vms, a->handle);
    if (v == NULL) {
        return KERR_INVAL;
    }
    pvr_vmctx_put(v);
    return KERR_OK;
}

/* One at a time changes a space, as it sleeps until the GPU was told. */
static void lock(struct pvr_vmctx *v) {
    sched_hold(1);
    while (v->locked) {
        (void)sched_wait_on(v, 0);
    }
    v->locked = true;
}

/* After a change, and after one that failed, which may have left tables. */
static void settle_and_unlock(struct pvr_vmctx *v) {
    if (pvr_vm_is_stale(&v->vm)) {
        pvr_gpu_forget_tables();
        pvr_vm_let_go(&v->vm);
    }
    v->locked = false;
    (void)sched_wake_on(v, 1);
    sched_hold(-1);
}

static uint32_t page_flags(const struct pvr_bo *bo) {
    return ((bo->flags & PVR_BO_BYPASS_DEVICE_CACHE) != 0 ? PVR_PAGE_SLC_BYPASS : 0) |
           ((bo->flags & PVR_BO_PM_FW_PROTECT) != 0 ? PVR_PAGE_PM_PROTECT : 0);
}

/* The area is held meanwhile: another thread may close the buffer. */
static int map_into(struct pvr_vmctx *v, const struct pvr_bo *bo, const struct map_args *a) {
    struct area *area = bo->area;
    uint32_t flags = page_flags(bo);
    int rc;
    area_get(area);
    lock(v);
    rc = pvr_vm_map(&v->vm, a->at, a->bytes, area, a->offset, flags);
    settle_and_unlock(v);
    area_put(area);
    return rc;
}

static int32_t map(struct drm_client *c, void *data) {
    const struct map_args *a = data;
    const struct pvr_bo *bo;
    struct pvr_vmctx *v;
    int rc;
    if (!pvr_gpu()->up) {
        return KERR_IO;
    }
    if (a->pad != 0 || a->flags != 0 || a->offset + a->bytes < a->offset ||
        !pvr_heaps_contain(&pvr_gpu()->core, a->at, a->bytes)) {
        return KERR_INVAL;
    }
    v = pvr_vmctx_get(c, a->vm);
    if (v == NULL) {
        return KERR_INVAL;
    }
    bo = pvr_bo_find(c, a->buffer);
    rc = bo == NULL ? KERR_NOENT : map_into(v, bo, a);
    pvr_vmctx_put(v);
    return rc;
}

static int32_t unmap(struct drm_client *c, void *data) {
    const struct unmap_args *a = data;
    struct pvr_vmctx *v = a->pad != 0 ? NULL : pvr_vmctx_get(c, a->vm);
    int rc;
    if (v == NULL) {
        return KERR_INVAL;
    }
    lock(v);
    rc = pvr_vm_unmap(&v->vm, a->at, a->bytes);
    settle_and_unlock(v);
    pvr_vmctx_put(v);
    return rc;
}

void pvr_vmctx_unmap_all(struct pvr_vmctx *v) {
    lock(v);
    while (v->vm.regions != NULL) {
        (void)pvr_vm_unmap(&v->vm, v->vm.regions->at, v->vm.regions->bytes);
    }
    settle_and_unlock(v);
}

static bool drop_one(uint32_t handle, void *obj, void *ctx) {
    (void)obj;
    pvr_vmctx_put(handles_remove(ctx, handle));
    return true;
}

void pvr_vmctx_drop_all(struct drm_client *c) {
    (void)handles_each(&c->vms, drop_one, &c->vms);
}

const struct drm_request *pvr_vmctx_request(uint32_t nr) {
    static const struct drm_request requests[] = {
        {DRM_IOWR(0x43, struct handle_args), true, create},
        {DRM_IOW(0x44, struct handle_args), true, destroy_one},
        {DRM_IOW(0x45, struct map_args), true, map},
        {DRM_IOW(0x46, struct unmap_args), true, unmap},
    };
    return nr >= 0x43u && nr <= 0x46u ? &requests[nr - 0x43u] : NULL;
}

/* ── faults ─────────────────────────────────────────────────────────────── */

void pvr_vmctx_say_fault(const struct pvr_vmctx *v, uint64_t at) {
    const struct pvr_region *below = pvr_vm_region_below(&v->vm, at), *here = pvr_vm_region(&v->vm, at);
    struct pvr_mmu_walk w;
    int rc = pvr_mmu_walk(&v->vm.mmu, at, &w);
    kprintf("pvr: GPU address 0x%llx in space %u: catalogue[%u] %08x, directory[%u] %016llx, table[%u] %016llx%s\n",
            (unsigned long long)at, v->id, w.pc_index, w.pc_entry, w.pd_index, (unsigned long long)w.pd_entry,
            w.pt_index, (unsigned long long)w.pt_entry, rc == KERR_OK ? "" : ": nothing is mapped there");
    if (here != NULL) {
        kprintf("pvr: it is in a mapping at 0x%llx of %llu bytes%s\n", (unsigned long long)here->at,
                (unsigned long long)here->bytes, (here->flags & PVR_PAGE_PM_PROTECT) != 0 ? ", which only the GPU's "
                "parameter manager may use" : "");
    } else if (below != NULL) {
        kprintf("pvr: the mapping before it, at 0x%llx of %llu bytes, ends %llu bytes below\n",
                (unsigned long long)below->at, (unsigned long long)below->bytes,
                (unsigned long long)(at - below->at - below->bytes));
    }
}

uint32_t pvr_vmctx_fault_text(const struct pvr_vmctx *v, uint64_t at, char *out, uint32_t room) {
    const struct pvr_region *below = pvr_vm_region_below(&v->vm, at), *here = pvr_vm_region(&v->vm, at);
    if (here != NULL) {
        return (uint32_t)kfmt_snprintf(out, room, "0x%llx, %llu bytes into a mapping at 0x%llx of %llu bytes%s",
                                       (unsigned long long)at, (unsigned long long)(at - here->at),
                                       (unsigned long long)here->at, (unsigned long long)here->bytes,
                                       (here->flags & PVR_PAGE_PM_PROTECT) != 0 ? " (the parameter manager's)" : "");
    }
    if (below != NULL) {
        return (uint32_t)kfmt_snprintf(out, room, "0x%llx, %llu bytes past the end of the mapping at 0x%llx of %llu bytes",
                                       (unsigned long long)at, (unsigned long long)(at - below->at - below->bytes),
                                       (unsigned long long)below->at, (unsigned long long)below->bytes);
    }
    return (uint32_t)kfmt_snprintf(out, room, "0x%llx, below every mapping", (unsigned long long)at);
}

/* ── the debugger ───────────────────────────────────────────────────────── */

static void say_space(const struct pvr_vmctx *v) {
    char line[200];
    (void)kfmt_snprintf(line, sizeof line,
                        "vm id=%u holders=%u root=0x%llx tables=%u bytes=%llu stale=%u firmware=0x%x\n", v->id,
                        v->refs, (unsigned long long)pvr_mmu_root(&v->vm.mmu), v->vm.mmu.tables,
                        (unsigned long long)v->vm.mmu.pages * PVR_MMU_PAGE, v->vm.mmu.stale, v->firmware.address);
    kdl_io_puts(line);
    for (const struct pvr_region *r = v->vm.regions; r != NULL; r = r->next) {
        (void)kfmt_snprintf(line, sizeof line, "region vm=%u at=0x%llx bytes=%llu area=%u offset=0x%llx flags=%u\n",
                            v->id, (unsigned long long)r->at, (unsigned long long)r->bytes, r->area->object.id,
                            (unsigned long long)r->offset, r->flags);
        kdl_io_puts(line);
    }
}

static void say_walk(const struct pvr_vmctx *v, uint64_t at) {
    struct pvr_mmu_walk w;
    char line[240];
    int rc = pvr_mmu_walk(&v->vm.mmu, at, &w);
    (void)kfmt_snprintf(line, sizeof line,
                        "walk vm=%u at=0x%llx pc=%u.0x%08x pd=%u.0x%016llx pt=%u.0x%016llx phys=0x%llx flags=%u rc=%d\n",
                        v->id, (unsigned long long)at, w.pc_index, w.pc_entry, w.pd_index,
                        (unsigned long long)w.pd_entry, w.pt_index, (unsigned long long)w.pt_entry,
                        (unsigned long long)w.phys, w.flags, rc);
    kdl_io_puts(line);
}

/* A number in hex, after 0x or not; false for anything else. */
static bool hex(const char *s, uint64_t *out) {
    *out = 0;
    s += s[0] == '0' && s[1] == 'x' ? 2 : 0;
    for (; (*s >= '0' && *s <= '9') || (*s >= 'a' && *s <= 'f'); s++) {
        *out = *out * 16u + (uint64_t)(*s <= '9' ? *s - '0' : *s - 'a' + 10);
    }
    return *s == '\0';
}

static int cmd_mmu(int argc, char **argv, void *ctx) {
    uint64_t at = 0;
    (void)ctx;
    if (argc > 2 || (argc == 2 && !hex(argv[1], &at))) {
        kdl_io_puts("error=usage\n");
        return 1;
    }
    for (const struct pvr_vmctx *v = all; v != NULL; v = v->next) {
        if (argc == 2) {
            say_walk(v, at);
        } else {
            say_space(v);
        }
    }
    return 0;
}

void pvr_vmctx_install_commands(void) {
    (void)kdl_add_command("pvr_mmu", "pvr_mmu [gpu address]: the GPU's address spaces, or a walk in each", cmd_mmu,
                          NULL);
}
