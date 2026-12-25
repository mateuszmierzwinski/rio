/* sysinfo — the layout of the system-information area (plan K8.4).
 *
 * What a monitor samples (processors, memory, load, temperature, mounts and
 * every process) kept by the kernel in a few pages a program maps read-only
 * (`/dev/system_info`, kernel/sysarea.h), as BeOS's `get_system_info` was one
 * call and not a tree of files. A sample is then a copy of memory: no open,
 * no read, no text to parse, no kernel lock.
 *
 * **Read as a whole or not at all.** The kernel makes `changes` odd before
 * it rewrites the area and even after. A reader notes `changes`, copies the
 * area, and reads `changes` again: an odd value, or two that differ, and the
 * copy is thrown away and taken again.
 *
 * Little-endian, fixed offsets, pinned by the asserts below and by the Go
 * decoder's tests (userland/quokkaos/internal/stats). A change of layout is
 * a new `version`; a reader refuses a version it does not know. */
#ifndef MINIKERN_CORE_SYSINFO_H
#define MINIKERN_CORE_SYSINFO_H

#include <stddef.h>
#include <stdint.h>

#define SYSINFO_MAGIC 0x534f4952u /* "RIOS" */
#define SYSINFO_VERSION 1u
#define SYSINFO_PAGES 8u
#define SYSINFO_BYTES (SYSINFO_PAGES * 4096u)
#define SYSINFO_CPUS_MAX 8u
#define SYSINFO_PROCS_MAX 256u
#define SYSINFO_MOUNTS_MAX 16u

struct sysinfo_header {
    uint32_t magic;
    uint32_t version;
    uint32_t changes;     /* odd while the kernel writes */
    uint32_t bytes;       /* of the area that mean something */
    uint64_t sampled_ns;  /* the uptime this picture was taken at */
    uint64_t switches;    /* context switches since boot */
    uint64_t total_kb;
    uint64_t free_kb;
    uint64_t available_kb; /* free and what of the cache nobody uses */
    uint64_t cached_kb;
    uint64_t dirty_kb;
    uint32_t load[3];      /* 1, 5 and 15 minutes, in hundredths */
    uint32_t runnable;     /* threads */
    uint32_t threads;
    uint32_t fill_us;      /* what taking this picture cost, under the kernel lock */
    int32_t temp_millidegrees;
    uint32_t temp_valid;   /* 0: the sensor gave nothing to believe */
    uint32_t ncpus, cpus_at, cpu_bytes; /* the tables: how many, where, a record's size */
    uint32_t nprocs, procs_at, proc_bytes;
    uint32_t nmounts, mounts_at, mount_bytes;
    uint32_t reserved;
    char kernel[64]; /* /proc/version's line, NUL-ended */
    uint8_t pad[48];
};

/* One hart's time in hundredths of a second since it joined. */
struct sysinfo_cpu {
    uint64_t user, system, idle;
};

struct sysinfo_proc {
    uint32_t pid, ppid, uid, fds;
    int32_t nice;
    uint32_t state; /* 'R' or 'Z' */
    uint64_t memory_bytes;
    uint64_t alive_s;
    uint64_t cpu_ns; /* in user mode */
    char name[32];
};

struct sysinfo_mount {
    char source[32];
    char at[64];
    char type[16];
};

_Static_assert(sizeof(struct sysinfo_header) == 256, "the header is 256 bytes");
_Static_assert(offsetof(struct sysinfo_header, changes) == 8, "changes at 8");
_Static_assert(offsetof(struct sysinfo_header, total_kb) == 32, "memory at 32");
_Static_assert(offsetof(struct sysinfo_header, load) == 72, "load at 72");
_Static_assert(offsetof(struct sysinfo_header, temp_millidegrees) == 96, "temperature at 96");
_Static_assert(offsetof(struct sysinfo_header, ncpus) == 104, "tables at 104");
_Static_assert(offsetof(struct sysinfo_header, kernel) == 144, "kernel at 144");
_Static_assert(sizeof(struct sysinfo_cpu) == 24, "a cpu record is 24 bytes");
_Static_assert(sizeof(struct sysinfo_proc) == 80, "a process record is 80 bytes");
_Static_assert(sizeof(struct sysinfo_mount) == 112, "a mount record is 112 bytes");
_Static_assert(sizeof(struct sysinfo_header) + SYSINFO_CPUS_MAX * sizeof(struct sysinfo_cpu) +
                       SYSINFO_PROCS_MAX * sizeof(struct sysinfo_proc) +
                       SYSINFO_MOUNTS_MAX * sizeof(struct sysinfo_mount) <= SYSINFO_BYTES,
               "the tables fit the area");

#endif
