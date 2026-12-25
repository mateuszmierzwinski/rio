#include "kernel/sysarea.h"

#include <stdbool.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/mem.h"

#define PICTURE_EVERY_NS 1000000000ull

static struct {
    phys_t base;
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

/* Takes a picture: `changes` is odd from the first store to the last, so a
 * reader that copied meanwhile knows (core/sysinfo.h). */
static void take_a_picture(void) {
    struct sysinfo_header *h = header();
    uint64_t began = timer_ns();
    struct sysarea_tables t;
    __atomic_store_n(&h->changes, h->changes + 1u, __ATOMIC_SEQ_CST);
    h->magic = SYSINFO_MAGIC;
    h->version = SYSINFO_VERSION;
    t = lay_out(h);
    area.fill(h, &t);
    h->sampled_ns = began;
    h->fill_us = (uint32_t)((timer_ns() - began) / 1000u);
    __atomic_store_n(&h->changes, h->changes + 1u, __ATOMIC_SEQ_CST);
    area.pictures++;
}

static void picture_from_beat(void) {
    if (area.holders > 0) {
        take_a_picture();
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
    if (rc != KERR_OK) {
        return rc;
    }
    for (uint32_t i = 0; i < SYSINFO_BYTES; i++) {
        ((uint8_t *)header())[i] = 0;
    }
    area.fill = fill;
    rc = chardev_register(&(struct chardev){.path = SYSAREA_PATH,
                                            .ops = &sysarea_ops,
                                            .owner = {.mode = 0444u, .uid = 0, .gid = 0},
                                            .major = 10,
                                            .minor = 250});
    return rc != KERR_OK ? rc : timer_add_housekeeping_every(picture_from_beat, PICTURE_EVERY_NS);
}

uint64_t sysarea_pictures(void) {
    return area.pictures;
}
