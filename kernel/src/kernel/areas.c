/* areas — see areas.h. */
#include "kernel/areas.h"

#include <stddef.h>

#include "arch/riscv/layout.h"
#include "arch/riscv/mmu.h"
#include "arch/riscv/pgtable.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/kdl_cmd.h"
#include "core/kdl_io.h"
#include "core/pmm.h"
#include "drivers/ccache_jh7110.h"
#include "kernel/klock.h"
#include "kernel/mem.h"
#include "lib/kfmt.h"

/* "DDR for system port", the JH7110's memory map (areas.md 1.1). */
#define JH7110_ALIAS 0x400000000ull

#define MIB_PAGES (1024u * 1024u / AREA_PAGE)
#define POOL_ALIGN 512u /* 2 MiB, so that a large page can map from its start */

static struct pmm pool; /* npages 0: there is none */
static uint32_t pool_bitmap[PMM_BITMAP_WORDS(AREAS_POOL_MIB_MAX * MIB_PAGES)];
static uint32_t elsewhere;
static bool flushes;

/* ── frames ─────────────────────────────────────────────────────────────── */

static bool in_the_pool(phys_t phys) {
    return phys >= pool.base && phys - pool.base < (phys_t)pool.npages * AREA_PAGE;
}

static void breathe(void);

static void zero(phys_t phys, uint32_t pages) {
    volatile uint64_t *at = mmu_phys_to_virt(phys);
    for (uint64_t i = 0; i < (uint64_t)pages * AREA_PAGE / sizeof *at; i++) {
        at[i] = 0;
        if (i % (64u * AREA_PAGE / sizeof *at) == 64u * AREA_PAGE / sizeof *at - 1u) {
            breathe();
        }
    }
}

/* Single frames come from a program's share of memory, so that a program
 * which makes areas without end is refused before the kernel is short. */
static int take(uint32_t pages, phys_t *phys) {
    int rc;
    if (pages == 1) {
        return mem_alloc_zeroed_user_page(phys);
    }
    rc = pool.npages == 0 ? KERR_NOMEM : pmm_alloc(&pool, pages, 1, phys);
    if (rc != KERR_OK) {
        rc = mem_alloc_user_pages(pages, 1, phys);
        elsewhere += rc == KERR_OK ? 1u : 0u;
    }
    if (rc == KERR_OK) {
        zero(*phys, pages);
    }
    return rc;
}

static void give(phys_t phys, uint32_t pages) {
    klock_tag(KLOCK_TAG_STEP + 0x192u);
    int rc = in_the_pool(phys) ? pmm_free(&pool, phys, pages) : mem_free_pages(phys, pages);
    if (rc != KERR_OK) {
        kprintf("areas: %u frames at %llx would not go back (rc %d)\n", pages,
                (unsigned long long)phys, rc);
    }
}

/* **The flush is made with the kernel lock let go** (plan K4.2, 2026-12-29).
 * It is a store to the cache controller for each line, of memory the caller
 * already holds, and needs nothing the lock guards; under the film the
 * display server's "fresh" requests for the pictures it drew were 460 holds
 * a second, 0.66 s of every 20 with every other hart behind them. The lock
 * comes back still the same call's. core/area.c already lets others in
 * between two runs of a long flush, so its caller's state is no more
 * exposed than it was. */
static void flush(phys_t phys, uint64_t bytes) {
    bool held = klock_held();
    uint64_t call = klock_hold_syscall_now();
    if (!flushes) {
        return;
    }
    klock_exit(held);
    (void)ccache_flush_range(phys, bytes);
    if (held) {
        (void)klock_enter();
        if (call != ~0ull) {
            klock_tag(KLOCK_TAG_SYSCALL + call);
        }
        klock_tag(KLOCK_TAG_STEP + 0x190u); /* a long hold that begins here is whatever came after a flush */
    }
}

/* Long work lets the other harts in between two steps. */
static void breathe(void) {
    bool held = klock_held();
    klock_exit(held);
    if (held) {
        (void)klock_enter();
    }
}

/* ── the kernel's view ──────────────────────────────────────────────────── */

#define WINDOW_PAGES ((uint32_t)(AREA_MAP_BYTES / AREA_PAGE))

static struct pmm window; /* addresses, kept as frames are */
static uint32_t window_bitmap[PMM_BITMAP_WORDS(WINDOW_PAGES)];

#define MAPS_BETWEEN_BREATHS 64u /* pages mapped between two looks at who waits for the lock: a quarter of a millisecond */

/* Takes `pages` of mappings from `at` away, on every hart. */
static void clear(uint64_t at, uint32_t pages) {
    for (uint32_t i = 0; i < pages; i++) {
        (void)pgtable_unmap(mmu_kernel_table(), at + (uint64_t)i * AREA_PAGE);
    }
    mmu_flush_tlb_everywhere();
}

/* **The window's root entry must be there before the first process copies the
 * root**: one that appears later is in no process's table, and the kernel
 * faults on it in whoever's context it runs. */
static void open_the_window(void) {
    phys_t some = 0;
    if (mem_alloc_pages(1, 1, &some) == KERR_OK &&
        pgtable_map(mmu_kernel_table(), AREA_MAP_BASE, some, AREA_PAGE, PT_PROT_RW) == KERR_OK) {
        clear(AREA_MAP_BASE, 1);
        pmm_init(&window, AREA_MAP_BASE, WINDOW_PAGES, window_bitmap);
        pmm_release(&window, AREA_MAP_BASE, AREA_MAP_BYTES);
    }
    (void)mem_free_pages(some, 1);
}

/* Maps every page of a at `at`; on failure none.
 *
 * **Others are let in on the way** (plan K4.2, 2026-12-29): a page costs
 * about 3.8 µs, so a browser's 32 MiB buffer was one hold of the kernel
 * lock of 31 ms, the longest of its start, with the pointer and the sound
 * behind it. The window's range is this caller's alone until it returns,
 * and the area is the caller's to map, so nothing another hart does in
 * between can see the half-made mapping. */
static int map_pages(const struct area *a, uint64_t at) {
    for (uint32_t i = 0; i < a->pages; i++) {
        phys_t phys = 0;
        int rc;
        if (i % MAPS_BETWEEN_BREATHS == MAPS_BETWEEN_BREATHS - 1u) {
            klock_let_others_in_when_long();
        }
        (void)area_phys(a, (uint64_t)i * AREA_PAGE, &phys, NULL); /* the frame alone: the run was counted anew for every page */
        phys = a->cache == AREA_UNCACHED ? mmu_uncached(phys) : phys;
        rc = pgtable_map(mmu_kernel_table(), at + (uint64_t)i * AREA_PAGE, phys, AREA_PAGE, PT_PROT_RW);
        if (rc != KERR_OK) {
            clear(at, i);
            return rc;
        }
    }
    mmu_flush_tlb_local();
    return KERR_OK;
}

/* One page more than the area: what runs past its end faults. */
static int map_in_the_window(struct area *a) {
    phys_t at = 0;
    int rc = window.npages == 0 ? KERR_NOMEM : pmm_alloc(&window, a->pages + 1u, 1, &at);
    klock_tag(KLOCK_TAG_STEP + 0x194u);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = map_pages(a, at);
    if (rc != KERR_OK) {
        (void)pmm_free(&window, at, a->pages + 1u);
        return rc;
    }
    a->kernel_map = (void *)(uintptr_t)at;
    return KERR_OK;
}

int area_map_kernel(struct area *a, void **at) {
    phys_t phys = 0;
    uint64_t run = 0;
    int rc = KERR_OK;
    if (a->kernel_map == NULL) {
        rc = area_phys(a, 0, &phys, &run);
        if (rc == KERR_OK && a->cache == AREA_CACHED && run == (uint64_t)a->pages * AREA_PAGE) {
            a->kernel_map = mmu_phys_to_virt(phys); /* in one piece: it is mapped already */
        } else if (rc == KERR_OK) {
            rc = map_in_the_window(a);
        }
    }
    *at = a->kernel_map;
    return rc;
}

static void unmap(struct area *a) {
    uint64_t at = (uint64_t)(uintptr_t)a->kernel_map;
    klock_tag(KLOCK_TAG_STEP + 0x193u);
    if (at >= AREA_MAP_BASE && at < AREA_MAP_BASE + AREA_MAP_BYTES) {
        clear(at, a->pages);
        (void)pmm_free(&window, at, a->pages + 1u);
    }
    a->kernel_map = NULL;
}

static void take_the_pool(uint32_t mib) {
    uint32_t pages = (mib > AREAS_POOL_MIB_MAX ? AREAS_POOL_MIB_MAX : mib) * MIB_PAGES;
    phys_t base = 0;
    if (pages == 0) {
        return;
    }
    if (mem_alloc_pages(pages, POOL_ALIGN, &base) != KERR_OK) {
        kprintf("areas: no %u MiB in one piece for contiguous areas\n", mib);
        return;
    }
    pmm_init(&pool, base, pages, pool_bitmap);
    pmm_release(&pool, base, (uint64_t)pages * AREA_PAGE);
    kprintf("areas: %u MiB at %llx for contiguous areas\n", pages / MIB_PAGES,
            (unsigned long long)base);
}

void areas_start(uint32_t pool_mib) {
    static const struct area_ports ports = {
        .alloc = kzalloc, .release = kfree, .take = take, .give = give, .flush = flush, .unmap = unmap,
        .breathe = breathe};
    area_init(&ports);
    open_the_window();
    take_the_pool(pool_mib);
}

void areas_find_the_cache(const struct fdt *fdt) {
    char path[64];
    flushes = fdt_find_compatible(fdt, "starfive,jh7110-syscrg", path, sizeof path) == KERR_OK &&
              ccache_init(fdt) == KERR_OK;
    if (flushes) {
        mmu_set_uncached_alias(JH7110_ALIAS);
    }
}

bool areas_uncached_is_real(void) {
    return flushes;
}

struct areas_pool areas_pool(void) {
    return (struct areas_pool){.pages = pool.npages, .free = pool.free, .elsewhere = elsewhere};
}

/* ── the debugger ───────────────────────────────────────────────────────── */

static const char *cache_of(const struct area *a) {
    if (a->cache == AREA_CACHED) {
        return "cached";
    }
    return flushes ? "uncached" : "uncached_as_cached";
}

static bool say_area(const struct area *a, void *ctx) {
    static const char *const locks[] = {"no_lock", "full_lock", "contiguous"};
    char line[200];
    (void)ctx;
    (void)kfmt_snprintf(line, sizeof line,
                        "area id=%u name=\"%s\" owner=%u bytes=%llu backed=%llu lock=%s cache=%s "
                        "holders=%u mapped=%u deleted=%u\n",
                        a->object.id, a->object.name, a->object.owner,
                        (unsigned long long)a->pages * AREA_PAGE,
                        (unsigned long long)a->backed * AREA_PAGE, locks[a->lock], cache_of(a),
                        a->refs, a->mapped, a->deleted ? 1u : 0u);
    kdl_io_puts(line);
    return true;
}

static int cmd_areas(int argc, char **argv, void *ctx) {
    const struct area_stats s = area_stats();
    char line[200];
    (void)argc;
    (void)argv;
    area_each(say_area, ctx);
    (void)kfmt_snprintf(line, sizeof line,
                        "total live=%u waiting=%u bytes=%llu made=%llu refused=%llu "
                        "pool_bytes=%llu pool_free=%llu elsewhere=%u\n",
                        s.live, s.waiting, (unsigned long long)s.pages * AREA_PAGE,
                        (unsigned long long)s.made, (unsigned long long)s.refused,
                        (unsigned long long)pool.npages * AREA_PAGE,
                        (unsigned long long)pool.free * AREA_PAGE, elsewhere);
    kdl_io_puts(line);
    return 0;
}

/* The runs of one area, which are its scatter list. */
static void say_runs(const struct area *a) {
    uint64_t run = 0;
    phys_t phys = 0;
    char line[96];
    for (uint64_t at = 0; area_phys(a, at, &phys, &run) == KERR_OK; at += run) {
        (void)kfmt_snprintf(line, sizeof line, "run offset=0x%llx phys=0x%llx bytes=%llu\n",
                            (unsigned long long)at, (unsigned long long)phys,
                            (unsigned long long)run);
        kdl_io_puts(line);
    }
}

static int cmd_area(int argc, char **argv, void *ctx) {
    uint32_t id = 0;
    const struct area *a;
    for (const char *s = argc == 2 ? argv[1] : ""; *s >= '0' && *s <= '9'; s++) {
        id = id * 10u + (uint32_t)(*s - '0');
    }
    a = area_find(id);
    if (a == NULL) {
        kdl_io_puts("error=no-such-area\n");
        return 1;
    }
    (void)say_area(a, ctx);
    say_runs(a);
    return 0;
}

void areas_install_commands(void) {
    (void)kdl_add_command("areas", "every area, and the pool", cmd_areas, NULL);
    (void)kdl_add_command("area", "area <id>: one, and where its frames are", cmd_area, NULL);
}
