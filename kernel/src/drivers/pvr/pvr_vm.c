/* pvr_vm — see pvr_vm.h. */
#include "drivers/pvr/pvr_vm.h"

#include <stddef.h>

#include "core/errno.h"

int pvr_vm_init(struct pvr_vm *vm, const struct pvr_mmu_ports *ports) {
    *vm = (struct pvr_vm){0};
    return pvr_mmu_init(&vm->mmu, ports);
}

static uint64_t end_of(const struct pvr_region *r) {
    return r->at + r->bytes;
}

static struct pvr_region *new_region(const struct pvr_vm *vm) {
    return vm->mmu.ports->alloc(sizeof(struct pvr_region));
}

static void free_region(const struct pvr_vm *vm, struct pvr_region *r) {
    if (r != NULL) {
        if (r->area != NULL) {
            area_put(r->area);
        }
        vm->mmu.ports->release(r);
    }
}

static void free_list(const struct pvr_vm *vm, struct pvr_region *r) {
    while (r != NULL) {
        struct pvr_region *next = r->next;
        free_region(vm, r);
        r = next;
    }
}

void pvr_vm_fini(struct pvr_vm *vm) {
    if (vm->mmu.root != NULL) {
        free_list(vm, vm->regions);
        free_list(vm, vm->gone);
        pvr_mmu_fini(&vm->mmu);
    }
    *vm = (struct pvr_vm){0};
}

/* Where a region at `at` belongs in the list: the link to the first that does
 * not end before it. */
static struct pvr_region **link_at(struct pvr_vm *vm, uint64_t at) {
    struct pvr_region **link = &vm->regions;
    while (*link != NULL && end_of(*link) <= at) {
        link = &(*link)->next;
    }
    return link;
}

const struct pvr_region *pvr_vm_region(const struct pvr_vm *vm, uint64_t at) {
    const struct pvr_region *r = vm->regions;
    while (r != NULL && end_of(r) <= at) {
        r = r->next;
    }
    return r != NULL && r->at <= at ? r : NULL;
}

const struct pvr_region *pvr_vm_region_below(const struct pvr_vm *vm, uint64_t at) {
    const struct pvr_region *below = NULL;
    for (const struct pvr_region *r = vm->regions; r != NULL && end_of(r) <= at; r = r->next) {
        below = r;
    }
    return below;
}

/* The part of r from `at` on becomes `tail`, behind it. */
static void split(struct pvr_region *r, uint64_t at, struct pvr_region *tail) {
    *tail = *r;
    tail->at = at;
    tail->bytes = end_of(r) - at;
    tail->offset = r->offset + (at - r->at);
    area_get(tail->area);
    r->bytes = at - r->at;
    r->next = tail;
}

/* Takes [at, end) out of the list. `*spare` is used when that cuts a region in
 * two. The page tables are not touched. */
static void cut(struct pvr_vm *vm, uint64_t at, uint64_t end, struct pvr_region **spare) {
    struct pvr_region **link = link_at(vm, at);
    while (*link != NULL && (*link)->at < end) {
        struct pvr_region *r = *link;
        if (r->at < at && end_of(r) > end) {
            split(r, end, *spare);
            *spare = NULL;
        }
        if (r->at < at) { /* its beginning stays */
            r->bytes = at - r->at;
            link = &r->next;
        } else if (end_of(r) > end) { /* its end stays */
            r->offset += end - r->at;
            r->bytes = end_of(r) - end;
            r->at = end;
            return;
        } else {
            *link = r->next;
            r->next = vm->gone;
            vm->gone = r;
        }
    }
}

/* The tables are there: none of these can fail. */
static void enter(struct pvr_vm *vm, const struct pvr_region *r) {
    phys_t phys = 0;
    uint64_t run = 0;
    for (uint64_t done = 0; done < r->bytes; done += run) {
        (void)area_phys(r->area, r->offset + done, &phys, &run);
        run = run < r->bytes - done ? run : r->bytes - done;
        (void)pvr_mmu_map(&vm->mmu, r->at + done, phys, run / PVR_MMU_PAGE, r->flags);
    }
}

static bool request_ok(uint64_t at, uint64_t bytes, const struct area *area, uint64_t offset) {
    uint64_t size = (uint64_t)area->pages * AREA_PAGE;
    return (at | bytes | offset) % PVR_MMU_PAGE == 0 && bytes != 0 && at < PVR_MMU_SPACE &&
           bytes <= PVR_MMU_SPACE - at && offset < size && bytes <= size - offset && area->lock != AREA_NO_LOCK;
}

int pvr_vm_map(struct pvr_vm *vm, uint64_t at, uint64_t bytes, struct area *area, uint64_t offset,
               uint32_t flags) {
    struct pvr_region *r, *spare;
    int rc;
    if (!request_ok(at, bytes, area, offset)) {
        return KERR_INVAL;
    }
    r = new_region(vm);
    spare = new_region(vm);
    rc = r == NULL || spare == NULL ? KERR_NOMEM : pvr_mmu_prepare(&vm->mmu, at, bytes / PVR_MMU_PAGE);
    if (rc != KERR_OK) {
        free_region(vm, r);
        free_region(vm, spare);
        return rc;
    }
    cut(vm, at, at + bytes, &spare);
    free_region(vm, spare);
    area_get(area);
    *r = (struct pvr_region){.at = at, .bytes = bytes, .area = area, .offset = offset, .flags = flags};
    enter(vm, r);
    r->next = *link_at(vm, at);
    *link_at(vm, at) = r;
    return KERR_OK;
}

int pvr_vm_unmap(struct pvr_vm *vm, uint64_t at, uint64_t bytes) {
    struct pvr_region **link = link_at(vm, at), *r = *link;
    if (r == NULL || r->at != at || r->bytes != bytes) {
        return KERR_NOENT;
    }
    (void)pvr_mmu_unmap(&vm->mmu, at, bytes / PVR_MMU_PAGE);
    *link = r->next;
    r->next = vm->gone;
    vm->gone = r;
    return KERR_OK;
}

bool pvr_vm_is_stale(const struct pvr_vm *vm) {
    return vm->mmu.stale != 0;
}

void pvr_vm_let_go(struct pvr_vm *vm) {
    vm->mmu.stale = 0;
    free_list(vm, vm->gone);
    vm->gone = NULL;
    pvr_mmu_free_unused(&vm->mmu);
}
