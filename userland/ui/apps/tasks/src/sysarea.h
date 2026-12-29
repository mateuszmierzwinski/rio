/* sysarea — one picture of the machine for the task manager (plan E4.20),
 * decoded from a copy of minikern's system-information area
 * (`/dev/system_info`, kernel/src/core/sysinfo.h): processors, memory, load,
 * temperature, mounts and every process. Pure: the caller maps the area and
 * hands over a copy; nothing here opens a file.
 *
 * **The copy is checked before it is believed**: the magic, the version, an
 * even `changes` (odd is the kernel in the middle of writing), and every
 * table inside the bytes given. A copy that fails is refused whole. */
#ifndef RIO_TASKS_SYSAREA_H
#define RIO_TASKS_SYSAREA_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SYSAREA_CPUS 8u
#define SYSAREA_PROCESSES 256u
#define SYSAREA_MOUNTS 16u

struct sysarea_cpu {
    uint64_t busy, total; /* hundredths of a second since the hart joined */
    uint32_t percent;     /* busy share since the picture before; 0 on a first picture */
};

struct sysarea_process {
    uint32_t pid, ppid, uid, fds;
    int32_t nice;
    char state; /* 'R' or 'Z' */
    uint64_t memory_kb;
    uint64_t alive_s;
    uint64_t cpu_ns;      /* in user mode, since it began */
    uint32_t cpu_permille; /* of one processor, since the picture before; 0 on a first sight */
    char name[32];
};

struct sysarea_mount {
    char source[32];
    char at[64];
    char type[16];
};

struct sysarea_picture {
    uint64_t sampled_ns; /* the uptime it was taken at */
    uint64_t switches;
    uint64_t total_kb, free_kb, available_kb, cached_kb, dirty_kb;
    uint32_t load[3]; /* 1, 5 and 15 minutes, in hundredths */
    uint32_t runnable, threads;
    int32_t temp_millidegrees;
    bool temp_valid;
    uint32_t cpu_percent; /* every processor together; 0 on a first picture */
    uint32_t ncpus, nprocesses, nmounts;
    struct sysarea_cpu cpu[SYSAREA_CPUS];
    struct sysarea_process process[SYSAREA_PROCESSES];
    struct sysarea_mount mount[SYSAREA_MOUNTS];
    char kernel[64];
};

/* The picture in `copy` (`bytes` of the area), rates left at zero. False, and
 * `out` untouched, when the copy cannot be believed. */
bool sysarea_decode(const uint8_t *copy, size_t bytes, struct sysarea_picture *out);

/* Fills `now`'s rates from the picture `before`: each processor's and the
 * whole machine's busy share, and each process's share of one processor (a
 * process is the same one when its pid and its name both match). A `before`
 * that is not older than `now` leaves the rates at zero. */
void sysarea_rates(const struct sysarea_picture *before, struct sysarea_picture *now);

/* Memory in use, kilobytes: the total less what is available. */
uint64_t sysarea_used_kb(const struct sysarea_picture *p);

#endif
