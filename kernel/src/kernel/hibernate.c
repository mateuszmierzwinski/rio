#include "kernel/hibernate.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/hibctx.h"
#include "arch/riscv/mmu.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/timer.h"
#include "core/bcache.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/hibimage.h"
#include "core/pmm.h"
#include "core/xfs/xfs.h"
#include "kernel/disk.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/xfsmount.h"
#include "core/lzblock.h"
#include "lib/crc32c.h"
#include "lib/kfmt.h"
#include "lib/sha256.h"

extern const char __kernel_start[], __rodata_end[];

#define PAGE HIB_PAGE_BYTES
#define CHUNK_PAGES 256u         /* 1 MiB a chunk: a CRC, compressed on its own */
#define FILE_MAX_PAGES 1048576u  /* a 4 GiB file: its block map is 8 MiB */
#define SLACK_PAGES 8192u        /* what memory may grow by between counting and the snapshot */
#define RUN_PAGES 512u           /* copies are reserved 2 MiB at a time, smaller when it must */
#define MAX_RUNS 16384u
#define FREEZE_LIMIT_NS 10000000000ull
#define FREEZE_POLL_NS 10000000ull
#define PARK_LIMIT_NS 2000000000ull
#define PARK_POLL_NS 1000000ull

/* A run of frames reserved for the copies. */
struct copy_run {
    phys_t base;
    uint32_t pages;
};

/* One attempt's memory and results. In the kernel's own data, so that a
 * restored kernel finds it as it was at the snapshot and gives the same
 * memory back (S1.5). */
static struct {
    uint64_t *offsets;     /* the file's pages on the disk, in bytes */
    uint32_t offsets_pages;
    uint32_t file_pages;
    uint64_t *frames;      /* the frame table: each saved page's address */
    uint32_t frames_pages;
    uint8_t *table;        /* the chunk table */
    uint32_t table_pages;
    uint64_t *gather;      /* a chunk's pages, together, to sum and compress */
    uint8_t *packed;       /* a chunk compressed */
    uint32_t *exclude;     /* one bit a frame: this attempt's own memory */
    uint32_t exclude_pages;
    struct copy_run runs[MAX_RUNS];
    uint32_t nruns;
    uint64_t capacity;     /* pages the runs hold */
    uint64_t pages;        /* pages saved */
    bool overflow;
    struct hib_context ctx;
    struct hib_header header;
} w;

/* What the last attempt did, for /proc/hibernate. */
struct hib_outcome {
    int result;
    uint64_t pages;
    uint64_t stored;       /* file pages the chunks took */
    uint64_t freeze_us, sync_us, snapshot_us, write_us;
    const char *why;
};

static struct hib_outcome last = {.why = "never tried"};

static struct hibernate_ports ports;

void hibernate_set_ports(const struct hibernate_ports *p) {
    ports = *p;
}

void hibernate_build_id(uint8_t out[32]) {
    sha256(__kernel_start, (size_t)((uintptr_t)__rodata_end - (uintptr_t)__kernel_start), out);
}

/* ── memory of our own ─────────────────────────────────────────────────── */

static uint64_t pages_for(uint64_t bytes) {
    return (bytes + PAGE - 1u) / PAGE;
}

static void exclude_frames(phys_t base, uint64_t pages) {
    const struct pmm *p = mem_frames();
    for (uint64_t i = 0; i < pages; i++) {
        uint64_t f = (base - p->base) / PAGE + i;
        w.exclude[f / 32u] |= 1u << (f % 32u);
    }
}

/* `pages` contiguous zeroed pages, kept out of the image. NULL when none. */
static void *own_pages(uint32_t pages) {
    phys_t at = 0;
    uint64_t *v;
    if (pages == 0u || mem_alloc_pages(pages, 1u, &at) != KERR_OK) {
        return NULL;
    }
    v = mmu_phys_to_virt(at);
    for (uint64_t i = 0; i < (uint64_t)pages * PAGE / 8u; i++) {
        v[i] = 0;
    }
    if (w.exclude != NULL) {
        exclude_frames(at, pages);
    }
    return v;
}

static void give_back(void *v, uint32_t pages) {
    if (v != NULL && pages != 0u) {
        (void)mem_free_pages(mmu_virt_to_phys(v), pages);
    }
}

/* Everything an attempt took, given back: by the kernel that wrote the
 * image, and by the one restored from it. */
static void give_back_everything(void) {
    for (uint32_t i = 0; i < w.nruns; i++) {
        (void)mem_free_pages(w.runs[i].base, w.runs[i].pages);
    }
    give_back(w.offsets, w.offsets_pages);
    give_back(w.frames, w.frames_pages);
    give_back(w.table, w.table_pages);
    give_back(w.gather, CHUNK_PAGES);
    give_back(w.packed, CHUNK_PAGES);
    give_back(w.exclude, w.exclude_pages);
    w.nruns = 0;
    w.capacity = 0; /* with the runs: a second hibernation reserves its own (S1.6, round 2) */
    w.pages = 0;
    w.offsets = NULL;
    w.frames = NULL;
    w.table = NULL;
    w.gather = NULL;
    w.packed = NULL;
    w.exclude = NULL;
}

/* Frames in use above the firmware, now. */
static uint64_t frames_in_use(phys_t firmware_end) {
    const struct pmm *p = mem_frames();
    uint64_t used = 0;
    for (uint32_t f = (uint32_t)((firmware_end - p->base) / PAGE); f < p->npages; f++) {
        used += (p->bitmap[f / 32u] >> (f % 32u)) & 1u;
    }
    return used;
}

/* Runs of frames for `pages` copies: 2 MiB at a time, smaller when memory
 * is broken up. KERR_NOMEM when it cannot be had. */
static int reserve_copies(uint64_t pages) {
    uint32_t size = RUN_PAGES;
    while (w.capacity < pages) {
        phys_t at = 0;
        if (w.nruns == MAX_RUNS) {
            return KERR_NOMEM;
        }
        if (mem_alloc_pages(size, 1u, &at) != KERR_OK) {
            if (size == 1u) {
                return KERR_NOMEM;
            }
            size /= 2u;
            continue;
        }
        exclude_frames(at, size);
        w.runs[w.nruns++] = (struct copy_run){at, size};
        w.capacity += size;
    }
    return KERR_OK;
}

/* The exclusion map first (it excludes itself), then the tables and the
 * copies, sized for what is in use now and some slack. */
static int reserve_memory(phys_t firmware_end) {
    const struct pmm *p = mem_frames();
    uint64_t want = frames_in_use(firmware_end) + SLACK_PAGES;
    w.exclude_pages = (uint32_t)pages_for(((uint64_t)p->npages + 31u) / 32u * 4u);
    w.exclude = own_pages(w.exclude_pages);
    if (w.exclude == NULL) {
        return KERR_NOMEM;
    }
    exclude_frames(mmu_virt_to_phys(w.exclude), w.exclude_pages);
    exclude_frames(mmu_virt_to_phys(w.offsets), w.offsets_pages);
    w.frames_pages = (uint32_t)pages_for(want * 8u);
    w.table_pages = (uint32_t)pages_for((want / CHUNK_PAGES + 1u) * HIB_CHUNK_ENTRY_BYTES);
    w.frames = own_pages(w.frames_pages);
    w.table = own_pages(w.table_pages);
    w.gather = own_pages(CHUNK_PAGES);
    w.packed = own_pages(CHUNK_PAGES);
    if (w.frames == NULL || w.table == NULL || w.gather == NULL || w.packed == NULL) {
        return KERR_NOMEM;
    }
    return reserve_copies(want);
}

/* ── the snapshot ──────────────────────────────────────────────────────── */

static bool excluded(uint32_t f) {
    return (w.exclude[f / 32u] >> (f % 32u) & 1u) != 0u;
}

static void copy_page(phys_t to, phys_t from) {
    uint64_t *d = mmu_phys_to_virt(to);
    const uint64_t *s = mmu_phys_to_virt(from);
    for (uint32_t i = 0; i < PAGE / 8u; i++) {
        d[i] = s[i];
    }
}

/* Where copy `i` goes: the runs, one after another. */
static phys_t copy_slot(uint64_t i) {
    for (uint32_t r = 0; r < w.nruns; r++) {
        if (i < w.runs[r].pages) {
            return w.runs[r].base + i * PAGE;
        }
        i -= w.runs[r].pages;
    }
    return 0;
}

/* Every used frame above the firmware that is not ours, in order. */
static void copy_used_frames(phys_t firmware_end) {
    const struct pmm *p = mem_frames();
    uint64_t n = 0;
    uint32_t run = 0, in_run = 0;
    for (uint32_t f = (uint32_t)((firmware_end - p->base) / PAGE); f < p->npages; f++) {
        if (((p->bitmap[f / 32u] >> (f % 32u)) & 1u) == 0u || excluded(f)) {
            continue;
        }
        if (n == w.capacity) {
            w.overflow = true;
            break;
        }
        copy_page(w.runs[run].base + (uint64_t)in_run * PAGE, p->base + (uint64_t)f * PAGE);
        w.frames[n++] = p->base + (uint64_t)f * PAGE;
        if (++in_run == w.runs[run].pages) {
            run++;
            in_run = 0;
        }
    }
    w.pages = n;
}

/* Every other hart stopped in the firmware, or a refusal; those that did
 * stop are started again on a refusal. */
static int park_the_others(void) {
    uint64_t until = timer_ns() + PARK_LIMIT_NS;
    sched_park_other_harts();
    while (sched_harts_not_parked() != 0u && timer_ns() < until) {
        (void)sched_sleep_until(timer_ns() + PARK_POLL_NS);
    }
    if (sched_harts_not_parked() == 0u) {
        return KERR_OK;
    }
    if (ports.restart_harts != NULL) {
        ports.restart_harts(sched_stop_parking());
    }
    last.why = "a hart would not park";
    return KERR_BUSY;
}

static void start_the_others(void) {
    uint64_t parked = sched_stop_parking();
    if (ports.restart_harts != NULL && parked != 0u) {
        ports.restart_harts(parked);
    }
}

/* Answers 1 when this returns a second time, in a restored kernel. Nothing
 * after the save may change this frame but `restored`: a restore comes back
 * into it as it was then (hibctx.h). */
static long take_the_snapshot(phys_t firmware_end) {
    bool were_on = hib_interrupts_off();
    long restored;
    w.overflow = false;
    w.header.snapshot_ns = timer_ns();
    w.header.snapshot_hart = smp_this_hart();
    __asm__ volatile("csrr %0, satp" : "=r"(w.header.kernel_satp));
    restored = hib_save_context(&w.ctx);
    if (restored == 0) {
        copy_used_frames(firmware_end);
    } else if (ports.resumed != NULL) {
        ports.resumed(w.header.snapshot_ns); /* before interrupts: stvec is the landing */
    }
    hib_interrupts_back(were_on);
    return restored;
}

/* ── writing ───────────────────────────────────────────────────────────── */

/* The file page `k` of the image, from `data`. */
static int write_file_page(uint64_t k, const void *data) {
    struct bcache *cache = disk_cache();
    if (cache == NULL || k >= w.file_pages) {
        return KERR_NOSPC;
    }
    return bcache_pwrite(cache, w.offsets[k], data, PAGE);
}

/* `pages` file pages from `k` on, out of the buffer `data`. */
static int write_buffer(uint64_t k, const void *data, uint64_t pages) {
    const uint8_t *b = data;
    int rc = KERR_OK;
    for (uint64_t i = 0; rc == KERR_OK && i < pages; i++) {
        rc = write_file_page(k + i, b + i * PAGE);
    }
    return rc;
}

/* `minikern.hibraw`: chunks stored raw, the control for size and time. */
static bool store_raw;

void hibernate_store_raw(bool raw) {
    store_raw = raw;
}

static uint32_t lz_table[LZB_TABLE_ENTRIES]; /* the compressor's: 16 KiB, never on a stack */

/* Chunk `c`'s copies, one after another in `gather`; returns their pages. */
static uint64_t gather_chunk(uint32_t c) {
    uint64_t pages = hib_chunk_pages(&w.header, c);
    for (uint64_t i = 0; i < pages; i++) {
        const uint64_t *from = mmu_phys_to_virt(copy_slot((uint64_t)c * CHUNK_PAGES + i));
        for (uint32_t q = 0; q < PAGE / 8u; q++) {
            w.gather[i * (PAGE / 8u) + q] = from[q];
        }
    }
    return pages;
}

/* The gathered chunk compressed, when that saves at least a page: its
 * length, the rest of its last page zeroed. 0: store it raw. */
static uint32_t pack_chunk(uint64_t pages) {
    size_t got;
    if (store_raw || pages < 2u) {
        return 0u;
    }
    got = lzb_compress((const uint8_t *)w.gather, pages * PAGE, w.packed, (pages - 1u) * PAGE, lz_table);
    for (size_t b = got; got != 0u && b % PAGE != 0u; b++) {
        w.packed[b] = 0;
    }
    return (uint32_t)got;
}

/* Chunk `c` written at file page `*k`, raw or compressed, its entry made. */
static int write_chunk(uint32_t c, uint64_t *k) {
    uint64_t pages = gather_chunk(c);
    struct hib_chunk e = {hib_chunk_crc(w.gather, pages * PAGE), pack_chunk(pages), (uint32_t)pages};
    int rc;
    if (e.stored_bytes != 0u) {
        e.stored_pages = (uint32_t)pages_for(e.stored_bytes);
    }
    rc = write_buffer(*k, e.stored_bytes != 0u ? w.packed : (const uint8_t *)w.gather, e.stored_pages);
    hib_chunk_put(w.table, c, &e);
    *k += e.stored_pages;
    return rc;
}

/* Every chunk, one after another from the pages' place; the header learns
 * how many file pages they took. */
static int write_the_chunks(void) {
    uint64_t k = w.header.pages_offset / PAGE;
    int rc = KERR_OK;
    for (uint32_t c = 0; rc == KERR_OK && c < w.header.chunks; c++) {
        rc = write_chunk(c, &k);
    }
    w.header.stored_pages = k - w.header.pages_offset / PAGE;
    return rc;
}

/* The header's fields, once the layout and both tables are known. */
static int fill_the_header(phys_t firmware_end) {
    const struct pmm *p = mem_frames();
    const struct xfs *fs = xfsmount_fs();
    uint64_t file_bytes = 0;
    (void)firmware_end;
    if (fs == NULL || !hib_layout(w.pages, CHUNK_PAGES, &w.header, &file_bytes) ||
        file_bytes > (uint64_t)w.file_pages * PAGE) {
        return KERR_NOSPC;
    }
    w.header.version = HIB_VERSION;
    hibernate_build_id(w.header.build_id);
    for (uint32_t i = 0; i < HIB_UUID_BYTES; i++) {
        w.header.volume_uuid[i] = fs->uuid[i];
    }
    w.header.volume_log = (uint64_t)fs->log_cycle << 32 | fs->log_head;
    w.header.ram_base = p->base;
    w.header.ram_bytes = (uint64_t)p->npages * PAGE;
    w.header.pages = w.pages;
    w.header.restore_frame = w.runs[0].base;
    w.header.resume_cookie = mmu_virt_to_phys(&w.ctx);
    return KERR_OK;
}

/* The pages (compressed chunk by chunk, which makes the chunk table), the
 * tables, then the header — last, so a header on the disk always describes
 * pages and tables that are there. */
static int write_the_image(phys_t firmware_end) {
    static uint8_t header[HIB_HEADER_BYTES]; /* a page: too much for a kernel stack */
    int rc = fill_the_header(firmware_end);
    if (rc != KERR_OK) {
        return rc;
    }
    rc = write_the_chunks();
    w.header.frames_crc = hib_chunk_crc(w.frames, w.pages * 8u);
    w.header.chunks_crc = hib_chunk_crc(w.table, (uint64_t)w.header.chunks * HIB_CHUNK_ENTRY_BYTES);
    rc = rc != KERR_OK ? rc
                       : write_buffer(w.header.frames_offset / PAGE, w.frames,
                                      (w.header.chunks_offset - w.header.frames_offset) / PAGE);
    rc = rc != KERR_OK ? rc
                       : write_buffer(w.header.chunks_offset / PAGE, w.table,
                                      (w.header.pages_offset - w.header.chunks_offset) / PAGE);
    rc = rc != KERR_OK ? rc : bcache_flush(disk_cache());
    hib_header_encode(&w.header, header);
    rc = rc != KERR_OK ? rc : write_file_page(0, header);
    return rc != KERR_OK ? rc : bcache_flush(disk_cache());
}

/* ── the steps ─────────────────────────────────────────────────────────── */

/* The image file's blocks, and the refusals that need nothing frozen. GPU
 * clients no longer refuse (S1.9): `let_go_of_the_gpu` quiets the GPU under them. */
static int prepare(const char *path) {
    w.offsets_pages = (uint32_t)pages_for((uint64_t)FILE_MAX_PAGES * 8u);
    w.offsets = own_pages(w.offsets_pages);
    if (w.offsets == NULL) {
        last.why = "no memory for the file's block map";
        return KERR_NOMEM;
    }
    if (xfsmount_map_file(path, w.offsets, FILE_MAX_PAGES, &w.file_pages) != KERR_OK) {
        last.why = "the image file is missing or not fully allocated";
        return KERR_NOENT;
    }
    return KERR_OK;
}

/* Every program paused, or a refusal naming the one that would not. */
static int freeze_programs(void) {
    uint64_t until = timer_ns() + FREEZE_LIMIT_NS;
    uint64_t tid;
    sched_freeze_all();
    while ((tid = sched_first_unfrozen()) != 0u && timer_ns() < until) {
        (void)sched_sleep_until(timer_ns() + FREEZE_POLL_NS);
    }
    if (tid != 0u) {
        kprintf("hibernate: thread %llu would not freeze\n", (unsigned long long)tid);
        last.why = "a thread would not freeze";
        return KERR_BUSY;
    }
    return KERR_OK;
}

/* What the board says about hibernating now, before anything is touched. */
static int ask_the_board(void) {
    const char *why = NULL;
    int rc = ports.may_hibernate != NULL ? ports.may_hibernate(&why) : KERR_OK;
    if (rc != KERR_OK) {
        kprintf("hibernate: refused: %s\n", why != NULL ? why : "the board says no");
        last.why = why != NULL ? why : "refused by the board";
    }
    return rc;
}

/* The GPU quiet before the snapshot: off, or asleep under its clients, whose
 * memory and the firmware's are in the image like the rest; a restored kernel
 * wakes it with the next job (S1.9). Jobs that do not end refuse. */
static int let_go_of_the_gpu(void) {
    int rc = ports.release_gpu != NULL ? ports.release_gpu() : KERR_OK;
    if (rc != KERR_OK) {
        kprintf("hibernate: the GPU would not go quiet (rc %d); not hibernating\n", rc);
        last.why = "the GPU's jobs would not end";
    }
    return rc;
}

static uint64_t us_since(uint64_t *mark) {
    uint64_t now = timer_ns(), us = (now - *mark) / 1000u;
    *mark = now;
    return us;
}

/* Steps 2 to 5, timed. Answers 1 for a restored kernel. */
/* Devices quiet, the other harts parked, the snapshot, and everything going
 * again: answers 1 in a restored kernel, else KERR_OK or why not. Both ways
 * out of the snapshot start the others and wake the devices. */
static int snapshot_alone(phys_t firmware_end) {
    int rc;
    long restored = 0;
    if (ports.quiet_devices != NULL) {
        ports.quiet_devices();
    }
    rc = park_the_others();
    if (rc == KERR_OK) {
        restored = take_the_snapshot(firmware_end);
    }
    start_the_others();
    if (restored != 0) {
        return 1; /* the devices are not powered: restart_devices wakes them */
    }
    if (ports.wake_devices != NULL) {
        ports.wake_devices();
    }
    return rc;
}

static int sync_snapshot_write(phys_t firmware_end, uint64_t *mark) {
    int rc = xfsmount_flush();
    last.sync_us = us_since(mark);
    if (rc == KERR_OK && ports.give_up_the_caches != NULL) {
        ports.give_up_the_caches();
    }
    rc = rc != KERR_OK ? rc : reserve_memory(firmware_end);
    if (rc != KERR_OK) {
        last.why = rc == KERR_NOMEM ? "not enough free memory for the copy" : "the volumes would not sync";
        return rc;
    }
    rc = snapshot_alone(firmware_end);
    last.snapshot_us = us_since(mark);
    if (rc != KERR_OK) {
        return rc; /* 1: restored */
    }
    rc = w.overflow ? KERR_NOSPC : write_the_image(firmware_end);
    last.write_us = us_since(mark);
    last.why = rc == KERR_OK ? "written" : w.overflow ? "memory grew during the snapshot" : "the image would not write or fit";
    return rc;
}

/* The snapshot is taken on the boot hart, so the harts that park are always
 * secondaries, started again the way they were at boot. */
static uint64_t move_to_the_boot_hart(void) {
    uint64_t was = sched_affinity();
    if (ports.boot_hart_index != NULL) {
        (void)sched_set_affinity(1ull << ports.boot_hart_index());
    }
    return was;
}

/* The snapshot came back in a restored kernel: its devices, reset by the
 * reboot, are started again before the programs thaw. */
static uint64_t restores; /* how many times this system came back from an image: a program that must
                           * do something after each (set the clock again: there is no clock chip)
                           * watches it in /proc/hibernate */

static int carry_on_restored(void) {
    last.why = "restored";
    restores++;
    if (ports.restart_devices != NULL) {
        ports.restart_devices();
    }
    return KERR_OK;
}

int hibernate(const char *path, enum hib_after after) {
    phys_t firmware_end = 0;
    uint64_t kernel_bytes = 0, mark = timer_ns(), affinity = move_to_the_boot_hart();
    int rc;
    mmu_kernel_phys_range(&firmware_end, &kernel_bytes);
    last = (struct hib_outcome){.why = "started"};
    rc = ask_the_board();
    rc = rc != KERR_OK ? rc : prepare(path);
    rc = rc != KERR_OK ? rc : freeze_programs();
    rc = rc != KERR_OK ? rc : let_go_of_the_gpu();
    last.freeze_us = us_since(&mark);
    rc = rc != KERR_OK ? rc : sync_snapshot_write(firmware_end, &mark);
    if (rc == 1) {
        rc = carry_on_restored();
    } else if (rc == KERR_OK && after != HIB_AFTER_TEST) {
        kprintf("hibernate: %llu pages written; %s\n", (unsigned long long)w.pages,
                after == HIB_AFTER_REBOOT ? "rebooting" : "powering off");
        (after == HIB_AFTER_REBOOT ? ports.reboot : ports.power_off)();
    }
    last.result = rc;
    last.pages = w.pages;
    last.stored = w.header.stored_pages;
    give_back_everything();
    sched_thaw_all();
    (void)sched_set_affinity(affinity);
    return rc;
}

uint32_t hibernate_file(char *out, uint32_t room) {
    size_t n = kfmt_snprintf(out, room,
                             "result: %d\nstate: %s\npages: %llu\nstored: %llu\nfreeze_us: %llu\nsync_us: %llu\n"
                             "snapshot_us: %llu\nwrite_us: %llu\nrestores: %llu\n",
                             last.result, last.why, (unsigned long long)last.pages, (unsigned long long)last.stored,
                             (unsigned long long)last.freeze_us, (unsigned long long)last.sync_us,
                             (unsigned long long)last.snapshot_us, (unsigned long long)last.write_us,
                             (unsigned long long)restores);
    return n < room ? (uint32_t)n : (room == 0u ? 0u : room - 1u);
}
