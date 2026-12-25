/* sysarea — `/dev/system_info`, the system's state as shared memory (K8.4).
 *
 * A character device anyone may open read-only and map `MAP_SHARED`,
 * `PROT_READ`: every mapper sees the kernel's own frames, laid out as
 * core/sysinfo.h says. The kernel takes a new picture once a second **only
 * while somebody holds the device open or mapped**; with nobody looking it
 * costs nothing. The first open takes one at once, so a mapper never reads
 * an empty area.
 *
 * The device has no `read`: it is memory, not a stream. */
#ifndef MINIKERN_KERNEL_SYSAREA_H
#define MINIKERN_KERNEL_SYSAREA_H

#include "core/sysinfo.h"

#define SYSAREA_PATH "/dev/system_info"

/* Fills everything but `magic`, `version`, `changes`, `bytes`, `sampled_ns`
 * and `fill_us`; the tables go where it is told. Called under the kernel
 * lock, into a draft no reader sees: it may let the lock go between two
 * records (`klock_let_others_in`), and may not sleep. */
struct sysarea_tables {
    struct sysinfo_cpu *cpus;
    struct sysinfo_proc *procs;
    struct sysinfo_mount *mounts;
};
typedef void (*sysarea_fill_fn)(struct sysinfo_header *h, const struct sysarea_tables *t);

/* Makes the device. KERR_NOMEM without frames for it. */
int sysarea_install(sysarea_fill_fn fill);

/* How many pictures were taken, and what the last cost: `/proc/klock`. */
uint64_t sysarea_pictures(void);

#endif
