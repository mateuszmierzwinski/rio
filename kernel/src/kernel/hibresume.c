#include "kernel/hibresume.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/hibctx.h"
#include "arch/riscv/hibtramp.h"
#include "arch/riscv/mmu.h"
#include "arch/riscv/sbi.h"
#include "arch/riscv/smp.h"
#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/hibimage.h"
#include "core/pmm.h"
#include "core/xfs/xfs.h"
#include "kernel/disk.h"
#include "kernel/hibernate.h"
#include "kernel/mem.h"
#include "kernel/xfsmount.h"
#include "lib/crc32c.h"

#define PAGE HIB_PAGE_BYTES
#define FILE_MAX_PAGES 1048576u

/* What the restore holds while it prepares. Lost with the booting kernel. */
static struct {
    uint64_t *offsets;
    uint32_t file_pages;
    struct hib_header h;
    uint8_t *frames;    /* the frame table, as read */
    uint8_t *crcs;
    uint32_t *dest;     /* one bit a frame: a saved page goes there */
    uint64_t *pairs;    /* (read into, goes to), physical */
} r;

static uint8_t header_page[HIB_HEADER_BYTES] __attribute__((aligned(4096)));

/* ── reading ───────────────────────────────────────────────────────────── */

static int read_file_page(uint64_t k, void *to) {
    struct bcache *cache = disk_cache();
    if (cache == NULL || k >= r.file_pages) {
        return KERR_IO;
    }
    return bcache_pread(cache, r.offsets[k], to, PAGE);
}

/* `pages` contiguous pages, mapped; NULL when there are none. */
static void *pages_of_memory(uint64_t pages) {
    phys_t at = 0;
    return pages == 0u || mem_alloc_pages((uint32_t)pages, 1u, &at) != KERR_OK ? NULL : mmu_phys_to_virt(at);
}

/* `pages` of the file from page `k`, into fresh memory. */
static uint8_t *read_region(uint64_t k, uint64_t pages) {
    uint8_t *to = pages_of_memory(pages);
    for (uint64_t i = 0; to != NULL && i < pages; i++) {
        if (read_file_page(k + i, to + i * PAGE) != KERR_OK) {
            return NULL;
        }
    }
    return to;
}

/* What this boot knows to hold the image against. */
static void expect(struct hib_expect *want) {
    const struct pmm *p = mem_frames();
    const struct xfs *fs = xfsmount_fs();
    phys_t kernel = 0;
    uint64_t bytes = 0;
    mmu_kernel_phys_range(&kernel, &bytes);
    hibernate_build_id(want->build_id);
    for (uint32_t i = 0; i < HIB_UUID_BYTES; i++) {
        want->volume_uuid[i] = fs != NULL ? fs->uuid[i] : 0u;
    }
    want->volume_log = fs != NULL ? (uint64_t)fs->log_cycle << 32 | fs->log_head : 0u;
    want->ram_base = p->base;
    want->ram_bytes = (uint64_t)p->npages * PAGE;
    want->firmware_end = kernel;
    want->file_bytes = (uint64_t)r.file_pages * PAGE;
}

/* The header, both tables, each checked. */
static enum hib_verdict read_and_check(void) {
    struct hib_expect want;
    enum hib_verdict v;
    expect(&want);
    if (read_file_page(0, header_page) != KERR_OK) {
        return HIB_TRUNCATED;
    }
    v = hib_header_check(header_page, &want, &r.h);
    if (v != HIB_OK) {
        return v;
    }
    r.frames = read_region(r.h.frames_offset / PAGE, (r.h.crcs_offset - r.h.frames_offset) / PAGE);
    r.crcs = read_region(r.h.crcs_offset / PAGE, (r.h.pages_offset - r.h.crcs_offset) / PAGE);
    if (r.frames == NULL || r.crcs == NULL) {
        return HIB_TRUNCATED;
    }
    v = hib_frames_check(r.frames, r.h.crcs_offset - r.h.frames_offset, &r.h, &want);
    return v != HIB_OK ? v : hib_crcs_check(r.crcs, r.h.pages_offset - r.h.crcs_offset, &r.h);
}

/* ── frames that are safe to use ───────────────────────────────────────── */

static uint64_t frame_index(phys_t at) {
    return (at - mem_frames()->base) / PAGE;
}

static bool is_destination(phys_t at) {
    uint64_t f = frame_index(at);
    return (r.dest[f / 32u] >> (f % 32u) & 1u) != 0u;
}

static int mark_destinations(void) {
    const struct pmm *p = mem_frames();
    r.dest = pages_of_memory(((uint64_t)p->npages / 32u * 4u + PAGE) / PAGE);
    if (r.dest == NULL) {
        return KERR_NOMEM;
    }
    for (uint64_t i = 0; i < ((uint64_t)p->npages + 31u) / 32u; i++) {
        r.dest[i] = 0;
    }
    for (uint64_t i = 0; i < r.h.pages; i++) {
        uint64_t f = frame_index(hib_frame(r.frames, i));
        r.dest[f / 32u] |= 1u << (f % 32u);
    }
    return KERR_OK;
}

/* `pages` contiguous frames, free now, where no saved page goes: what the
 * copy reads from, and what it runs on. A run that overlaps a destination
 * is kept aside (this kernel is leaving) and another one taken, for as long
 * as memory lasts — early in the boot the free frames come from low memory,
 * where the saved kernel's are too, so long runs of them are the rule. At
 * most every destination is kept aside once. 0 when memory runs out. */
static phys_t safe_frames(uint64_t pages) {
    for (;;) {
        phys_t at = 0;
        bool clear = true;
        if (mem_alloc_pages((uint32_t)pages, 1u, &at) != KERR_OK) {
            return 0;
        }
        for (uint64_t i = 0; i < pages && clear; i++) {
            clear = !is_destination(at + i * PAGE);
        }
        if (clear) {
            return at;
        }
    }
}

/* ── loading ───────────────────────────────────────────────────────────── */

/* Chunk `c`: each page read into a safe frame, the pair recorded, the
 * chunk's CRC checked. */
static enum hib_verdict load_chunk(uint32_t c) {
    uint64_t first = (uint64_t)c * r.h.chunk_pages;
    uint64_t end = first + r.h.chunk_pages < r.h.pages ? first + r.h.chunk_pages : r.h.pages;
    uint32_t crc = CRC32C_SEED;
    for (uint64_t i = first; i < end; i++) {
        phys_t into = safe_frames(1u);
        if (into == 0 || read_file_page(r.h.pages_offset / PAGE + i, mmu_phys_to_virt(into)) != KERR_OK) {
            return HIB_TRUNCATED;
        }
        crc = crc32c_update(crc, mmu_phys_to_virt(into), PAGE);
        r.pairs[i * 2u] = into;
        r.pairs[i * 2u + 1u] = hib_frame(r.frames, i);
    }
    return ~crc == (uint32_t)(r.crcs[c * 4u] | r.crcs[c * 4u + 1u] << 8 | (uint32_t)r.crcs[c * 4u + 2u] << 16 |
                              (uint32_t)r.crcs[c * 4u + 3u] << 24)
               ? HIB_OK
               : HIB_BAD_CHUNK;
}

static enum hib_verdict load_every_page(void) {
    phys_t pairs = 0;
    if (mark_destinations() != KERR_OK || (pairs = safe_frames((r.h.pages * 16u + PAGE - 1u) / PAGE)) == 0) {
        return HIB_TRUNCATED;
    }
    r.pairs = mmu_phys_to_virt(pairs);
    for (uint32_t c = 0; c < r.h.chunks; c++) {
        enum hib_verdict v = load_chunk(c);
        if (v != HIB_OK) {
            kprintf("hibernate: chunk %u of %u: %s\n", c, r.h.chunks, hib_verdict_name(v));
            return v;
        }
    }
    return HIB_OK;
}

/* ── the handoff ───────────────────────────────────────────────────────── */

/* The trampoline in a safe page, the plan in another; the trampoline's
 * physical address, 0 when there was no room. */
static phys_t lay_out_the_plan(phys_t *plan_at) {
    uint64_t bytes = (uint64_t)(uintptr_t)hib_trampoline_end - (uint64_t)(uintptr_t)hib_trampoline_start;
    phys_t code = safe_frames(1u), plan = safe_frames(1u);
    struct hib_plan *p;
    if (code == 0 || plan == 0 || bytes > PAGE) {
        return 0;
    }
    for (uint64_t i = 0; i < bytes; i++) {
        ((uint8_t *)mmu_phys_to_virt(code))[i] = (uint8_t)hib_trampoline_start[i];
    }
    p = mmu_phys_to_virt(plan);
    *p = (struct hib_plan){.pairs = mmu_virt_to_phys(r.pairs), .count = r.h.pages,
                           .ctx = r.h.resume_cookie, .satp = r.h.kernel_satp,
                           /* this build's address is the saved kernel's: the build id
                            * was checked, and the kernel is linked at one address */
                           .landing = (uint64_t)(uintptr_t)hib_resume_landing,
                           .trampoline = code, .target = r.h.snapshot_hart};
    *plan_at = plan;
    return code;
}

/* The header zeroed on the disk: the image is forgotten. */
static void clear_the_header(void) {
    struct bcache *cache = disk_cache();
    for (uint32_t i = 0; i < HIB_HEADER_BYTES; i++) {
        header_page[i] = 0;
    }
    if (cache == NULL || bcache_pwrite(cache, r.offsets[0], header_page, PAGE) != KERR_OK ||
        bcache_flush(cache) != KERR_OK) {
        kprintf("hibernate: **the image's header could not be cleared**\n");
    }
}

/* Starts the saved hart at the trampoline — through a relay when it is this
 * one — and stops this hart. Returns only when no hart could be started. */
static void hand_over(const struct hibresume_ports *ports, phys_t code, phys_t plan) {
    uint64_t me = smp_this_hart(), target = r.h.snapshot_hart, relay;
    phys_t relay_at = code + (phys_t)((uintptr_t)hib_relay_entry - (uintptr_t)hib_trampoline_start);
    long rc;
    if (target != me) {
        rc = sbi_hart_start(target, code, plan);
    } else {
        relay = ports->relay_hart != NULL ? ports->relay_hart(me) : UINT64_MAX;
        rc = relay == UINT64_MAX ? -1 : sbi_hart_start(relay, relay_at, plan);
    }
    if (rc != 0) {
        return;
    }
    for (;;) {
        (void)sbi_hart_stop();
    }
}

/* ── the whole ─────────────────────────────────────────────────────────── */

/* The image file's blocks. Says why not, unless there is simply no file. */
static bool map_the_file(const char *path) {
    int rc;
    r.offsets = pages_of_memory((uint64_t)FILE_MAX_PAGES * 8u / PAGE);
    if (r.offsets == NULL) {
        kprintf("hibernate: no memory to map %s\n", path);
        return false;
    }
    rc = xfsmount_map_file(path, r.offsets, FILE_MAX_PAGES, &r.file_pages);
    if (rc != KERR_OK && rc != KERR_NOENT) {
        kprintf("hibernate: %s cannot be mapped (rc %d)\n", path, rc);
    }
    return rc == KERR_OK && r.file_pages != 0u;
}

void hibresume_forget(const char *path) {
    if (map_the_file(path)) {
        clear_the_header();
    }
}

void hibresume_try(const char *path, const struct hibresume_ports *ports) {
    enum hib_verdict v;
    phys_t code, plan = 0;
    if (!map_the_file(path)) {
        return; /* no image file: nothing to say */
    }
    v = read_and_check();
    v = v == HIB_OK ? load_every_page() : v;
    if (v != HIB_OK) {
        if (v != HIB_NONE) {
            kprintf("hibernate: the image is not restored: %s; it is forgotten\n", hib_verdict_name(v));
            clear_the_header();
        }
        return;
    }
    code = lay_out_the_plan(&plan);
    kprintf("hibernate: restoring %llu pages on hart %llu\n", (unsigned long long)r.h.pages,
            (unsigned long long)r.h.snapshot_hart);
    clear_the_header();
    if (code == 0) {
        return;
    }
    ports->quiesce();
    (void)hib_interrupts_off();
    hand_over(ports, code, plan);
    kprintf("hibernate: **no hart would start for the restore**; rebooting\n");
    sbi_reboot();
}
