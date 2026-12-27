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

void spacelog_clear(void) {
    noted = 0;
}
