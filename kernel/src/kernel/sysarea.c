#include "kernel/sysarea.h"

#include <stdbool.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/mem.h"
#include "kernel/sched.h"

#define PICTURE_EVERY_NS 1000000000ull

static struct {
    phys_t base;
    phys_t draft;  /* where a picture is put together, out of every reader's sight */
    bool drafting; /* one at a time: the fill lets the kernel lock go between processes */
    sysarea_fill_fn fill;
    uint32_t holders; /* opens and mappings: pictures are taken while > 0 */
    uint64_t pictures;
} area;

static struct sysinfo_header *header(void) {
    return (struct sysinfo_header *)mmu_phys_to_virt(area.base);
}

/* Where the three tables lie, one after another behind the header. */
static struct sysarea_tables lay_out(struct sysinfo_header *h) {
    uint8_t *at = (uint8_t *)h;
    h->cpus_at = sizeof *h;
    h->cpu_bytes = sizeof(struct sysinfo_cpu);
    h->procs_at = h->cpus_at + SYSINFO_CPUS_MAX * h->cpu_bytes;
    h->proc_bytes = sizeof(struct sysinfo_proc);
    h->mounts_at = h->procs_at + SYSINFO_PROCS_MAX * h->proc_bytes;
    h->mount_bytes = sizeof(struct sysinfo_mount);
    h->bytes = h->mounts_at + SYSINFO_MOUNTS_MAX * h->mount_bytes;
    return (struct sysarea_tables){(struct sysinfo_cpu *)(at + h->cpus_at),
                                   (struct sysinfo_proc *)(at + h->procs_at),
                                   (struct sysinfo_mount *)(at + h->mounts_at)};
}

/* The draft shown: `changes` is odd from the first store to the last, so a
 * reader that copied meanwhile knows (core/sysinfo.h). Everything behind the
 * counter is copied; the counter is the area's own. */
static void show_the_draft(const struct sysinfo_header *draft) {
    struct sysinfo_header *h = header();
    uint32_t skip = (uint32_t)((const uint8_t *)&draft->changes - (const uint8_t *)draft) + sizeof draft->changes;
    __atomic_store_n(&h->changes, h->changes + 1u, __ATOMIC_SEQ_CST);
    h->magic = SYSINFO_MAGIC;
    h->version = SYSINFO_VERSION;
    for (uint32_t i = skip; i < SYSINFO_BYTES; i++) {
        ((uint8_t *)h)[i] = ((const uint8_t *)draft)[i];
    }
    __atomic_store_n(&h->changes, h->changes + 1u, __ATOMIC_SEQ_CST);
}

/* Takes a picture: put together in the draft, where the fill may let the
 * kernel lock go between processes (it took 9 ms in one hold with a browser
 * running, once a second, from the timer interrupt: plan K4.2), then shown
 * in one short copy. */
static void take_a_picture(void) {
    struct sysinfo_header *draft = (struct sysinfo_header *)mmu_phys_to_virt(area.draft);
    uint64_t began = timer_ns();
    struct sysarea_tables t;
    if (area.drafting) {
        return; /* another is on its way and will be shown */
    }
    area.drafting = true;
    t = lay_out(draft);
    area.fill(draft, &t);
    draft->sampled_ns = began;
    draft->fill_us = (uint32_t)((timer_ns() - began) / 1000u);
    show_the_draft(draft);
    area.drafting = false;
    area.pictures++;
}

/* The kernel thread that takes the pictures: for ever, one a second while
 * anybody looks. */
static void picture_taker(void *arg) {
    (void)arg;
    for (;;) {
        (void)sched_sleep_until(timer_ns() + PICTURE_EVERY_NS);
        if (area.holders > 0) {
            take_a_picture();
        }
    }
}

/* Read-only, whoever asks: nobody writes the kernel's picture. */
static int32_t sysarea_open(struct file *f) {
    if ((f->flags & O_ACCMODE) != O_RDONLY) {
        return KERR_ACCES;
    }
    if (area.holders++ == 0) {
        take_a_picture();
    }
    return KERR_OK;
}

static void sysarea_release(struct file *f) {
    (void)f;
    if (area.holders > 0) {
        area.holders--;
    }
}

static int32_t sysarea_map_page(struct file *f, uint64_t offset, phys_t *phys) {
    (void)f;
    if ((offset & (PAGE_SIZE - 1u)) != 0 || offset >= SYSINFO_BYTES) {
        return KERR_INVAL;
    }
    *phys = area.base + offset;
    return KERR_OK;
}

static uint64_t sysarea_size(struct file *f) {
    (void)f;
    return SYSINFO_BYTES;
}

static const struct file_ops sysarea_ops = {
    .open = sysarea_open,
    .release = sysarea_release,
    .map_page = sysarea_map_page,
    .size = sysarea_size,
};

int sysarea_install(sysarea_fill_fn fill) {
    int rc = mem_alloc_pages(SYSINFO_PAGES, 1u, &area.base);
    rc = rc != KERR_OK ? rc : mem_alloc_pages(SYSINFO_PAGES, 1u, &area.draft);
    if (rc != KERR_OK) {
        return rc;
    }
    for (uint32_t i = 0; i < SYSINFO_BYTES; i++) {
        ((uint8_t *)header())[i] = 0;
        ((uint8_t *)mmu_phys_to_virt(area.draft))[i] = 0;
    }
    area.fill = fill;
    rc = chardev_register(&(struct chardev){.path = SYSAREA_PATH,
                                            .ops = &sysarea_ops,
                                            .owner = {.mode = 0444u, .uid = 0, .gid = 0},
                                            .major = 10,
                                            .minor = 250});
    return rc != KERR_OK ? rc : sched_start_kernel_thread("system_info", picture_taker, NULL, 0);
}

uint64_t sysarea_pictures(void) {
    return area.pictures;
}
