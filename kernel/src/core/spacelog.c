#include "core/spacelog.h"

static struct spacelog_entry ring[SPACELOG_ENTRIES];
static uint64_t noted; /* how many notes ever: the next one's place is this modulo the ring */

int spacelog_keeps(uint64_t nr) {
    switch (nr) {
    case SPACELOG_BRK:
    case SPACELOG_MUNMAP:
    case SPACELOG_MREMAP:
    case SPACELOG_MMAP:
    case SPACELOG_MPROTECT:
    case SPACELOG_MADVISE:
        return 1;
    default:
        return 0;
    }
}

const char *spacelog_name(uint32_t nr) {
    switch (nr) {
    case SPACELOG_BRK:
        return "brk";
    case SPACELOG_MUNMAP:
        return "munmap";
    case SPACELOG_MREMAP:
        return "mremap";
    case SPACELOG_MMAP:
        return "mmap";
    case SPACELOG_MPROTECT:
        return "mprotect";
    case SPACELOG_MADVISE:
        return "madvise";
    default:
        return "?";
    }
}

void spacelog_note(const struct spacelog_entry *call) {
    ring[noted % SPACELOG_ENTRIES] = *call;
    noted++;
}

/* Whether [start, start + bytes) meets [lo, hi]. */
static int meets(uint64_t start, uint64_t bytes, uint64_t lo, uint64_t hi) {
    return bytes != 0 && start <= hi && (start >= lo || lo - start < bytes);
}

/* Whether the call named, or answered with, a range that meets [lo, hi]. */
static int reaches(const struct spacelog_entry *e, uint64_t lo, uint64_t hi) {
    if (e->result < 0) {
        return 0;
    }
    switch (e->nr) {
    case SPACELOG_MMAP:
        return meets((uint64_t)e->result, e->bytes, lo, hi);
    case SPACELOG_MREMAP:
        return meets(e->at, e->bytes, lo, hi) || meets((uint64_t)e->result, e->more, lo, hi);
    case SPACELOG_BRK:
        return 0; /* it names an end, not a range */
    default:
        return meets(e->at, e->bytes, lo, hi);
    }
}

/* The latest `most` calls of pid, oldest first: those that reach [lo, hi],
 * or all of them when `any`. */
static uint32_t latest_of(uint32_t pid, int any, uint64_t lo, uint64_t hi, struct spacelog_entry *out, uint32_t most) {
    uint64_t kept = noted < SPACELOG_ENTRIES ? noted : SPACELOG_ENTRIES;
    uint32_t found = 0;
    for (uint64_t back = 1; back <= kept && found < most; back++) {
        const struct spacelog_entry *e = &ring[(noted - back) % SPACELOG_ENTRIES];
        if (e->pid == pid && (any || reaches(e, lo, hi))) {
            out[found++] = *e;
        }
    }
    for (uint32_t i = 0; i < found / 2u; i++) { /* found newest first: turned round */
        struct spacelog_entry t = out[i];
        out[i] = out[found - 1u - i];
        out[found - 1u - i] = t;
    }
    return found;
}

uint32_t spacelog_about(uint32_t pid, uint64_t addr, struct spacelog_entry *out, uint32_t most) {
    return latest_of(pid, 0, addr, addr, out, most);
}

uint32_t spacelog_near(uint32_t pid, uint64_t addr, uint64_t margin, struct spacelog_entry *out, uint32_t most) {
    uint64_t lo = addr > margin ? addr - margin : 0u, hi = addr + margin < addr ? UINT64_MAX : addr + margin;
    return latest_of(pid, 0, lo, hi, out, most);
}

uint32_t spacelog_latest(uint32_t pid, struct spacelog_entry *out, uint32_t most) {
    return latest_of(pid, 1, 0, 0, out, most);
}

/* The length a call asked for: mremap's is its new one. */
static uint64_t asked_bytes(const struct spacelog_entry *e) {
    return e->nr == SPACELOG_MREMAP ? e->more : e->nr == SPACELOG_BRK ? 0u : e->bytes;
}

static int of_a_file(const struct spacelog_entry *e) {
    return e->nr == SPACELOG_MMAP && e->fd >= 0;
}

/* Counts e in the kind it is of, a new one when there is room. */
static uint32_t count_in(struct spacelog_count *out, uint32_t kinds, uint32_t most, const struct spacelog_entry *e) {
    for (uint32_t i = 0; i < kinds; i++) {
        if (out[i].pid == e->pid && out[i].nr == e->nr && out[i].bytes == asked_bytes(e) &&
            out[i].of_a_file == of_a_file(e)) {
            out[i].times++;
            return kinds;
        }
    }
    if (kinds < most) {
        out[kinds] = (struct spacelog_count){.pid = e->pid, .nr = e->nr, .bytes = asked_bytes(e), .times = 1,
                                             .of_a_file = of_a_file(e)};
        return kinds + 1u;
    }
    return kinds;
}

static void commonest_first(struct spacelog_count *out, uint32_t kinds) {
    for (uint32_t i = 1; i < kinds; i++) {
        struct spacelog_count moved = out[i];
        uint32_t at = i;
        for (; at > 0 && out[at - 1u].times < moved.times; at--) {
            out[at] = out[at - 1u];
        }
        out[at] = moved;
    }
}

uint32_t spacelog_counts(struct spacelog_count *out, uint32_t most) {
    uint64_t kept = noted < SPACELOG_ENTRIES ? noted : SPACELOG_ENTRIES;
    uint32_t kinds = 0;
    for (uint64_t back = 1; back <= kept; back++) {
        const struct spacelog_entry *e = &ring[(noted - back) % SPACELOG_ENTRIES];
        if (e->result >= 0) {
            kinds = count_in(out, kinds, most, e);
        }
    }
    commonest_first(out, kinds);
    return kinds;
}

void spacelog_clear(void) {
    noted = 0;
}
