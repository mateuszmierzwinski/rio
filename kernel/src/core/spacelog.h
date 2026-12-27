#ifndef MINIKERN_CORE_SPACELOG_H
#define MINIKERN_CORE_SPACELOG_H

#include <stdint.h>

/* The address-space calls programs made lately, kept so that a fault can be
 * set beside them: "who took this address away, or put something else
 * there" is the question a store or a load into memory that was just good
 * asks, and by then the call that did it has long returned (2026-12-27,
 * found wanting with Firefox: `docs/ui/firefox-port.md`). Pure; the caller
 * holds whatever lock keeps two notes apart. */

#define SPACELOG_ENTRIES 4096u

/* The calls kept: Linux's numbers on this architecture. */
#define SPACELOG_BRK 214u
#define SPACELOG_MUNMAP 215u
#define SPACELOG_MREMAP 216u
#define SPACELOG_MMAP 222u
#define SPACELOG_MPROTECT 226u
#define SPACELOG_MADVISE 233u

struct spacelog_entry {
    uint32_t pid, nr;
    uint64_t tid;
    uint64_t at, bytes, more; /* the call's first three arguments */
    int64_t result;
    int32_t fd; /* mmap's descriptor: negative for memory with no file behind it */
};

/* Whether a call of this number is one the log keeps. */
int spacelog_keeps(uint64_t nr);

/* One call that returned, into the ring (the oldest goes). */
void spacelog_note(const struct spacelog_entry *call);

/* The calls of `pid` that reached `addr`, oldest first, the latest `most` of
 * them: how many were written to `out`. A call reaches an address when the
 * address is in the range it named, or in the range it answered with (a
 * mapping's new place); a call that failed reaches nothing. */
uint32_t spacelog_about(uint32_t pid, uint64_t addr, struct spacelog_entry *out, uint32_t most);

/* The same for the calls that came within `margin` bytes of `addr` on
 * either side: a neighbour's unmapping that took more than it named. */
uint32_t spacelog_near(uint32_t pid, uint64_t addr, uint64_t margin, struct spacelog_entry *out, uint32_t most);

/* The latest `most` calls of `pid`, whatever they named, oldest first: how
 * many were written to `out`. What the process did to its address space
 * just before something went wrong with it. */
uint32_t spacelog_latest(uint32_t pid, struct spacelog_entry *out, uint32_t most);

/* How often the kept calls asked for the same thing: one line for each
 * (process, call, length) seen, with how many of the kept calls were that.
 * A program that maps and unmaps the same lengths every frame shows here as
 * its largest counts. */
struct spacelog_count {
    uint32_t pid, nr;
    uint64_t bytes;
    uint32_t times;
    int of_a_file; /* an mmap of a descriptor: a device's or a file's memory, not the allocator's */
};

/* The kinds among the kept calls that succeeded, the commonest first: how
 * many were written to `out`. Kinds past `most` are left out, the rarest
 * of those met first. */
uint32_t spacelog_counts(struct spacelog_count *out, uint32_t most);

/* The call's name, for a report. */
const char *spacelog_name(uint32_t nr);

/* Forgets everything: for tests. */
void spacelog_clear(void);

#endif
