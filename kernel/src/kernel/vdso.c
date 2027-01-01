#include "kernel/vdso.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "kernel/mem.h"

#define PAGE_BYTES 4096u

extern const uint8_t vdso_image[], vdso_image_end[];

_Static_assert(offsetof(struct vvar, frequency) == 32, "vdso.S reads the rate at 32");
_Static_assert(offsetof(struct wallclock_view, epoch_at_ns) == 24, "vdso.S reads the epoch's words at 8, 16, 24");

_Static_assert(offsetof(struct vvar, coarse_ns) == 40, "vdso.S reads the coarse time at 40");
_Static_assert(offsetof(struct vvar, counter_offset) == 48, "vdso.S reads the counter's offset at 48");

static phys_t data_frame, image_frame;
static bool installed;
static struct vvar *page;

/* **Only forward**: two harts tell their times in either order, and the
 * later one must stay. One word, so a program reads it whole. */
void vdso_note_offset(uint64_t counter_ticks) {
    if (page != NULL) {
        __atomic_store_n(&page->counter_offset, counter_ticks, __ATOMIC_RELAXED);
    }
}

void vdso_note_time(uint64_t now_ns) {
    uint64_t seen;
    if (page == NULL) {
        return;
    }
    seen = __atomic_load_n(&page->coarse_ns, __ATOMIC_RELAXED);
    while (seen < now_ns &&
           !__atomic_compare_exchange_n(&page->coarse_ns, &seen, now_ns, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
}

static void note_time_on_the_beat(void) {
    vdso_note_time(timer_ns());
}

int vdso_install(void) {
    phys_t pair = 0;
    struct vvar *v;
    uint8_t *image;
    uint64_t bytes = (uint64_t)(vdso_image_end - vdso_image);
    if (bytes > PAGE_BYTES || mem_alloc_pages(2, 1, &pair) != KERR_OK) {
        return KERR_NOMEM;
    }
    v = mmu_phys_to_virt(pair);
    image = mmu_phys_to_virt(pair + PAGE_BYTES);
    for (uint32_t i = 0; i < PAGE_BYTES; i++) {
        ((uint8_t *)v)[i] = 0;
        image[i] = i < bytes ? vdso_image[i] : 0;
    }
    v->frequency = timer_frequency();
    v->coarse_ns = timer_ns();
    wallclock_show_in(&v->clock);
    page = v;
    (void)timer_add_housekeeping_hook(note_time_on_the_beat); /* a program that never enters the kernel still gets 10 ms */
    data_frame = pair;
    image_frame = pair + PAGE_BYTES;
    installed = true;
    return KERR_OK;
}

bool vdso_frames(phys_t *data, phys_t *image) {
    *data = data_frame;
    *image = image_frame;
    return installed;
}
