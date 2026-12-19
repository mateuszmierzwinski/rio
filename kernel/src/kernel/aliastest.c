/* aliastest — see aliastest.h. */
#include "kernel/aliastest.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/timer.h"
#include "arch/riscv/trap.h"
#include "core/errno.h"
#include "drivers/ccache_jh7110.h"
#include "kernel/mem.h"
#include "kernel/procfs.h"
#include "kernel/proctext.h"

#define ALIAS_OFFSET 0x400000000ull
#define PAGES 16u
#define WORDS ((uint32_t)(PAGES * PAGE_SIZE / 8u))
#define LINE_WORDS 8u
#define LINES (WORDS / LINE_WORDS)

static struct {
    phys_t phys;
    volatile uint64_t *cached;
    volatile uint64_t *alias;
    uint64_t stamp;     /* what the last pattern was made of */
    uint32_t left_by;   /* the hart that left the buffer dirty at the last read */
    bool left_dirty;
} m;

static void fence(void) {
    __asm__ volatile("fence iorw, iorw" : : : "memory");
}

/* A new pattern through `to`; every word of it differs from the last one. */
static void fill(volatile uint64_t *to) {
    m.stamp += 0x1000000ull;
    for (uint32_t i = 0; i < WORDS; i++) {
        to[i] = m.stamp + i;
    }
    fence();
}

/* How many lines, read through `from`, hold the pattern whole. */
static uint32_t lines_with(const volatile uint64_t *from, uint64_t stamp) {
    uint32_t whole = 0;
    for (uint32_t line = 0; line < LINES; line++) {
        bool same = true;
        for (uint32_t w = 0; w < LINE_WORDS; w++) {
            uint32_t i = line * LINE_WORDS + w;
            same = same && from[i] == stamp + i;
        }
        whole += same ? 1u : 0u;
    }
    return whole;
}

/* Something a cache may spoil by itself, by dropping a line early: told, not
 * judged. */
static void tell(struct text *t, const char *what, uint32_t lines) {
    put(t, "%s=%u/%u (a cache may drop a line at any time)\n", what, lines, LINES);
}

static void flush(void) {
    (void)ccache_flush_range(m.phys, PAGES * PAGE_SIZE);
}

static void say(struct text *t, const char *what, uint32_t lines, uint32_t want) {
    put(t, "%s=%u/%u %s\n", what, lines, LINES, lines == want ? "as-expected" : "UNEXPECTED");
}

/* ── the three facts, and the danger beside them ────────────────────────── */

/* Fact 1: what is written through the alias is in memory, with no flush. The
 * cached side was emptied before, so it fetches from memory. And a line the
 * cache already holds is not told: the two sides are not coherent. */
static void alias_writes(struct text *t) {
    uint64_t old;
    flush();
    fill(m.alias);
    say(t, "alias_write_is_in_memory", lines_with(m.cached, m.stamp), LINES);
    old = m.stamp; /* now held, clean, by the cache */
    fill(m.alias);
    tell(t, "cache_keeps_its_old_line", lines_with(m.cached, old));
}

/* Fact 2: a cached write stays in the cache until it is flushed. Lines the
 * cache has written back by itself show early: 4 times in 200 on the board. */
static void cached_writes(struct text *t) {
    flush();
    fill(m.cached);
    tell(t, "cached_write_seen_unflushed", lines_with(m.alias, m.stamp));
    flush();
    say(t, "cached_write_seen_flushed", lines_with(m.alias, m.stamp), LINES);
}

/* Fact 3: reading through the alias needs nothing first, even while the cache
 * holds the old bytes. */
static void alias_reads(struct text *t) {
    (void)lines_with(m.cached, m.stamp); /* into the cache */
    fill(m.alias);                       /* the device writes */
    say(t, "alias_read_is_fresh", lines_with(m.alias, m.stamp), LINES);
    flush();
    say(t, "cached_read_after_sync", lines_with(m.cached, m.stamp), LINES);
}

/* Why the CPU must keep off what the device owns: there is no "invalidate"
 * here, so a sync writes the CPU's dirty line over the device's bytes. */
static void the_danger(struct text *t) {
    uint64_t dirty;
    flush();
    fill(m.cached);
    dirty = m.stamp;
    fill(m.alias);
    flush();
    tell(t, "dirty_line_overwrites_device", lines_with(m.alias, dirty));
}

/* ── another hart's cache ───────────────────────────────────────────────── */

/* The last read left the buffer dirty in its hart's cache. Flushed from this
 * one, is it in memory? Says nothing when the reader is still on that hart. */
static void what_the_other_hart_left(struct text *t) {
    uint32_t me = smp_hart_index();
    if (m.left_dirty && m.left_by != me) {
        put(t, "other_hart wrote=%u flushed_by=%u seen_before=%u/%u ", m.left_by, me,
            lines_with(m.alias, m.stamp), LINES);
        flush();
        say(t, "seen_after", lines_with(m.alias, m.stamp), LINES);
    }
}

static void leave_it_dirty(void) {
    flush();
    fill(m.cached);
    m.left_by = smp_hart_index();
    m.left_dirty = true;
}

/* ── atomics ────────────────────────────────────────────────────────────── */

static uint64_t trapped; /* the cause of the last expected trap, + 1 */
static trap_handler_fn everything_else; /* the kernel's own handler, meanwhile */

#define LOAD_ACCESS_FAULT 5u
#define STORE_ACCESS_FAULT 7u
#define SSTATUS_SPP 0x100ull /* the trap came from the kernel */

static bool step_over(struct trapframe *tf) {
    bool ours = (tf->sstatus & SSTATUS_SPP) != 0 &&
                (tf->scause == LOAD_ACCESS_FAULT || tf->scause == STORE_ACCESS_FAULT);
    if (!ours) {
        return everything_else != NULL && everything_else(tf);
    }
    trapped = tf->scause + 1u;
    tf->sepc += 4u; /* none of the three is a compressed instruction */
    return true;
}

static void say_atomic(struct text *t, const char *what, uint64_t value, uint64_t memory) {
    if (trapped != 0) {
        put(t, "%s=trap cause=%llu\n", what, (unsigned long long)(trapped - 1u));
    } else {
        put(t, "%s=ran returned=%llx memory=%llx\n", what, (unsigned long long)value,
            (unsigned long long)memory);
    }
}

/* What an AMO and LR/SC do there. A trap is an access fault: an answer, which
 * a program would get as a signal. */
static void atomics(struct text *t) {
    uint64_t old = 0, failed = 9;
    everything_else = trap_set_expected(step_over);
    m.alias[0] = 0x100;
    fence();
    trapped = 0;
    __asm__ volatile(".option push\n\t.option norvc\n\tamoadd.d %0, %2, (%1)\n\t.option pop"
                     : "+r"(old) : "r"(m.alias), "r"(1ull) : "memory");
    say_atomic(t, "amoadd", old, m.alias[0]);
    m.alias[0] = 0x200;
    fence();
    trapped = 0;
    old = 0;
    __asm__ volatile("lr.d %0, (%1)" : "+r"(old) : "r"(m.alias) : "memory");
    say_atomic(t, "lr", old, m.alias[0]);
    trapped = 0;
    __asm__ volatile("lr.d %0, (%2)\n\tsc.d %1, %3, (%2)"
                     : "+r"(old), "+r"(failed) : "r"(m.alias), "r"(0x300ull) : "memory");
    say_atomic(t, "lr_sc", failed, m.alias[0]);
    (void)trap_set_expected(everything_else);
}

/* ── cost ───────────────────────────────────────────────────────────────── */

static uint64_t ns_to_read(const volatile uint64_t *from) {
    uint64_t began = timer_ns();
    for (uint32_t i = 0; i < WORDS; i++) {
        (void)from[i];
    }
    fence();
    return timer_ns() - began;
}

static uint64_t ns_to_fill(volatile uint64_t *to) {
    uint64_t began = timer_ns();
    fill(to);
    return timer_ns() - began;
}

static void costs(struct text *t) {
    uint64_t cached_write = ns_to_fill(m.cached), cached_read = ns_to_read(m.cached), flushed;
    uint64_t began = timer_ns();
    flush();
    flushed = timer_ns() - began;
    put(t, "ns_for_64K cached_write=%llu cached_read=%llu flush=%llu alias_write=%llu alias_read=%llu\n",
        (unsigned long long)cached_write, (unsigned long long)cached_read,
        (unsigned long long)flushed, (unsigned long long)ns_to_fill(m.alias),
        (unsigned long long)ns_to_read(m.alias));
}

static uint32_t alias_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    what_the_other_hart_left(&t);
    put(&t, "hart=%u phys=%llx lines=%u\n", smp_hart_index(), (unsigned long long)m.phys, LINES);
    alias_writes(&t);
    cached_writes(&t);
    alias_reads(&t);
    the_danger(&t);
    atomics(&t);
    costs(&t);
    leave_it_dirty();
    return t.at;
}

int aliastest_install(const struct fdt *fdt) {
    char path[64];
    int rc;
    if (fdt_find_compatible(fdt, "starfive,jh7110-syscrg", path, sizeof path) != KERR_OK) {
        return KERR_NOENT;
    }
    rc = ccache_init(fdt);
    rc = rc != KERR_OK ? rc : mem_alloc_pages(PAGES, 1, &m.phys);
    if (rc != KERR_OK) {
        return rc;
    }
    m.cached = mmu_phys_to_virt(m.phys);
    m.alias = mmu_map_device(m.phys + ALIAS_OFFSET, PAGES * PAGE_SIZE);
    return m.alias == NULL ? KERR_NOMEM : procfs_add("/proc/uncached_alias", alias_file);
}
