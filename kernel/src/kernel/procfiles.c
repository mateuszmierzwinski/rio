#include "kernel/filecache.h"
#include "kernel/filepages.h"
#include "kernel/procfiles.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>

#include "arch/riscv/sbi.h"
#include "arch/riscv/smp.h"
#include "arch/riscv/timer.h"
#include "arch/riscv/trap.h"
#include "core/caps.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/loadavg.h"
#include "core/proclabels.h"
#include "core/utsname.h"
#include "core/vfs.h"
#include "core/vma.h"
#include "kernel/disk.h"
#include "kernel/labels.h"
#include "kernel/mem.h"
#include "kernel/procfs.h"
#include "kernel/netpolicy.h"
#include "kernel/procnet.h"
#include "kernel/areas.h"
#include "kernel/proctext.h"
#include "kernel/klock.h"
#include "kernel/sched.h"
#include "kernel/swap.h"
#include "kernel/socket.h"
#include "kernel/synthfs.h"
#include "kernel/sysarea.h"
#include "kernel/uspace.h"
#include "kernel/volumes.h"
#include "kernel/wallclock.h"
#include "lib/kfmt.h"

/* The process a /proc/self (or /proc/<pid>) file describes. */
static const struct uproc *subject(void) {
    uint32_t pid = procfs_subject();
    return pid == 0 ? uspace_current() : uspace_by_pid(pid);
}

/* Whether the caller may see p's memory layout: its own process, one of
 * its own uid, or with CAP_SYS_PTRACE — Linux's rule for maps, which gives
 * away exactly what address randomisation hides. */
static bool layout_visible(const struct uproc *p) {
    const struct uproc *me = uspace_current();
    return p == me || me == NULL || p->uid == uspace_euid() || uspace_capable(CAP_SYS_PTRACE);
}

static const char *name_of_pid(uint32_t pid) {
    const struct uproc *p = uspace_by_pid(pid);
    return p != NULL ? p->name : NULL;
}

static uint32_t uid_of_pid(uint32_t pid) {
    const struct uproc *p = uspace_by_pid(pid);
    return p != NULL ? p->uid : UINT32_MAX;
}

#define PROT_R 1u
#define PROT_W 2u
#define PROT_X 4u

/* `/proc/self/maps`: one line per region, Linux's layout. Files show no
 * device, inode or name: the region records the open file, not its path. */
/* MAPS_NAME_COLUMN: Linux pads a named mapping's line to this column
 * (25 + 6 * sizeof(void *) - 1) before the name; measured on this board,
 * refs/linux-oracle/proc/2026-12-18-linux-proc-formats.txt. */
#define MAPS_NAME_COLUMN 73u

/* put_maps_line writes one mapping as Linux does: addresses at least eight
 * hex digits, `s` for a shared mapping and `p` for a private one, and a
 * name, when there is one, from column 73. */
static void put_maps_line(struct text *t, const struct vma *v) {
    uint32_t start = t->at;
    put(t, "%08llx-%08llx %c%c%c%c %08llx 00:00 0", (unsigned long long)v->start,
        (unsigned long long)v->end, (v->prot & PROT_R) != 0 ? 'r' : '-',
        (v->prot & PROT_W) != 0 ? 'w' : '-', (v->prot & PROT_X) != 0 ? 'x' : '-',
        (v->flags & VMA_SHARED) != 0 ? 's' : 'p', (unsigned long long)v->offset);
    if ((v->flags & VMA_GROWSDOWN) != 0) {
        while (t->at - start < MAPS_NAME_COLUMN && t->at + 1u < t->room) {
            put(t, " ");
        }
        put(t, "[stack]");
    }
    put(t, "\n");
}

static uint32_t maps_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    const struct uproc *p = subject();
    if (p != NULL && !layout_visible(p)) {
        return 0; /* another user's layout: an empty file, as Linux gives */
    }
    for (uint32_t i = 0; p != NULL && i < p->vmas.n; i++) {
        const struct vma *v = &p->vmas.v[i];
        put_maps_line(&t, v);
    }
    return t.at;
}

/* `/proc/self/exe`: the link to the executable. Another user's process
 * gives an empty target (readlink then answers EACCES), as Linux hides it. */
static uint32_t exe_link(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    const struct uproc *p = subject();
    if (p == NULL || !layout_visible(p)) {
        return 0;
    }
    put(&t, "%s", p->exe);
    return t.at;
}

/* `/proc/<pid>/fd/<n>`: what descriptor n is. Shown to whoever may see the
 * process's memory layout, which is Linux's rule for both. */
_Static_assert(PROCFS_DESCRIPTORS == FD_MAX, "/proc/<pid>/fd must reach every descriptor");

static uint32_t fd_target(uint32_t pid, uint32_t n, char *out, uint32_t room) {
    const struct uproc *p = pid == 0 ? uspace_current() : uspace_by_pid(pid);
    if (p == NULL || n >= FD_MAX || p->fds[n] == NULL || !layout_visible(p)) {
        return 0;
    }
    return file_describe(p->fds[n], out, room);
}

/* A process's thread by id, 0 for its first; NULL when it has none such. */
static const struct uproc *process_with(uint32_t pid, uint32_t *tid) {
    const struct uproc *p = pid == 0 ? uspace_current() : uspace_by_pid(pid);
    *tid = p != NULL && *tid == 0 ? p->pid : *tid;
    return p != NULL && sched_proc_of(*tid) == p ? p : NULL;
}

/* `/proc/<pid>/task/<tid>/comm`: the thread's name and a newline. */
static uint32_t thread_name(uint32_t pid, uint32_t tid, char *out, uint32_t room) {
    struct text t = {out, room, 0};
    if (process_with(pid, &tid) != NULL) {
        put(&t, "%s\n", sched_name_of(tid));
    }
    return t.at;
}

static uint32_t thread_at(uint32_t pid, uint32_t index) {
    const struct uproc *p = pid == 0 ? uspace_current() : uspace_by_pid(pid);
    return p != NULL ? (uint32_t)sched_thread_of(p, index) : 0;
}

/* `/proc/self/status`: the name and the identity lines. */
static uint32_t status_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    const struct uproc *p = subject();
    if (p == NULL) {
        return 0;
    }
    put(&t, "Name:\t%s\nPid:\t%u\nPPid:\t%u\n", p->name, p->pid, p->parent_pid);
    put(&t, "Uid:\t%u\t%u\t%u\t%u\n", p->uid, p->euid, p->suid, p->euid);
    put(&t, "Gid:\t%u\t%u\t%u\t%u\n", p->gid, p->egid, p->sgid, p->egid);
    put(&t, "Threads:\t%u\n", sched_live_threads_of(p));
    return t.at;
}

/* `/proc/<pid>/labels`: what the process is to the display, by the access it
 * holds at this moment, one label a line (E2.12). Written by the process
 * itself, "desktop" or "-desktop" sets or clears its mark. */
static uint32_t labels_file(char *out, uint32_t room) {
    const struct uproc *p = subject();
    return p != NULL ? proclabels_format(labels_of(p), out, room) : 0u;
}

static bool put_object(const struct kobject *o, void *to) {
    struct text *t = to;
    put(t, "%08x %s %u %s\n", o->id, kobject_type_name(o->type), o->owner, o->name);
    return t->at + KOBJ_NAME_MAX * 2u < t->room;
}

/* `/proc/kobjects`: every named object of the kernel, one a line: its id,
 * what it is, the process it belongs to (0 the kernel's), its name. As many
 * as fit the file. */
static uint32_t kobjects_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    (void)kobject_each(KOBJ_NONE, put_object, &t);
    return t.at;
}

static uint32_t uptime_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    uint64_t cs = timer_ns() / 10000000ull;
    put(&t, "%llu.%02llu 0.00\n", (unsigned long long)(cs / 100u), (unsigned long long)(cs % 100u));
    return t.at;
}

/* The load averages and when they were last sampled. Updated by whichever
 * gets there first — the 5 s housekeeping beat, or a reader catching up on
 * the samples an idle machine (dynamic ticks: no beat) did not take — and
 * by one of them at a time (`load.busy`); a reader that loses the race
 * reports the values as they stand. */
static struct {
    struct loadavg avg;
    uint64_t sampled_at;
    bool busy;
} load;

/* At most an hour of missed samples is replayed: past that every average
 * has long converged on the count, so more would only spend time. */
#define LOAD_CATCH_UP_MAX 720u

/* Takes every sample due by now, each with the count as it is now, less
 * `self` threads: a reader is running only because it is reading, and
 * counting it would hold an idle machine at 1.00. */
static void catch_up_load_less(uint32_t self) {
    uint64_t now = timer_ns();
    uint32_t taken = 0;
    if (__atomic_test_and_set(&load.busy, __ATOMIC_ACQUIRE)) {
        return;
    }
    uint32_t runnable = sched_runnable_threads();
    runnable = runnable > self ? runnable - self : 0u;
    while (now - load.sampled_at >= LOADAVG_PERIOD_NS && taken < LOAD_CATCH_UP_MAX) {
        loadavg_sample(&load.avg, runnable);
        load.sampled_at += LOADAVG_PERIOD_NS;
        taken++;
    }
    if (taken == LOAD_CATCH_UP_MAX) {
        load.sampled_at = now;
    }
    __atomic_clear(&load.busy, __ATOMIC_RELEASE);
}

/* The 5 s beat's sample: it interrupts whatever runs, which counts. */
static void sample_load_from_beat(void) {
    catch_up_load_less(0);
}

/* Linux's format: three averages, running/total threads, the last pid. */
static uint32_t loadavg_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    const struct uproc *p = uspace_current();
    uint32_t h[3];
    catch_up_load_less(1);
    for (uint32_t i = 0; i < 3u; i++) {
        h[i] = loadavg_hundredths(&load.avg, i);
    }
    put(&t, "%u.%02u %u.%02u %u.%02u %u/%u %u\n", h[0] / 100u, h[0] % 100u, h[1] / 100u,
        h[1] % 100u, h[2] / 100u, h[2] % 100u, sched_runnable_threads(), sched_live_threads(),
        p != NULL ? p->pid : 0u);
    return t.at;
}

/* U74_ISA is what Linux 7.3.9 reports for this board's U74 harts (from
 * the tree's riscv,isa-extensions), the same string minikern runs on:
 * refs/linux-oracle/proc/2026-12-18-linux-proc-formats.txt. */
#define U74_ISA "rv64imafdc_zicntr_zicsr_zifencei_zihpm_zaamo_zalrsc_zca_zcd_zba_zbb"

/* SBI base extension (SBI_EXT_BASE, arch/riscv/sbi.h): the machine's vendor, architecture and
 * implementation ids, which M-mode CSRs only firmware can read. */
#define SBI_BASE_GET_MVENDORID 4
#define SBI_BASE_GET_MARCHID 5
#define SBI_BASE_GET_MIMPID 6

/* machine_id asks the firmware for one of the three ids (0 if it cannot). */
static uint64_t machine_id(long fid) {
    struct sbi_ret r = sbi_call(SBI_EXT_BASE, fid, 0, 0, 0, 0);
    return r.error == 0 ? (uint64_t)r.value : 0;
}

/* `/proc/cpuinfo`, in Linux's riscv layout: one block per hart that runs
 * programs (the S7 monitor core does not), with the machine ids. */
static uint32_t cpuinfo_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    uint64_t vendor = machine_id(SBI_BASE_GET_MVENDORID), arch = machine_id(SBI_BASE_GET_MARCHID);
    uint64_t imp = machine_id(SBI_BASE_GET_MIMPID);
    uint32_t n = 0;
    for (uint32_t i = 0; i < smp_hart_count(); i++) {
        const struct smp_hart *h = smp_hart(i);
        if (h == NULL || !h->has_sv39) {
            continue;
        }
        put(&t, "processor\t: %u\nhart\t\t: %llu\nisa\t\t: " U74_ISA "\n", n++,
            (unsigned long long)h->id);
        put(&t, "mmu\t\t: sv39\nuarch\t\t: sifive,u74-mc\n");
        put(&t, "mvendorid\t: 0x%llx\nmarchid\t\t: 0x%llx\nmimpid\t\t: 0x%llx\n",
            (unsigned long long)vendor, (unsigned long long)arch, (unsigned long long)imp);
        put(&t, "hart isa\t: " U74_ISA "\n\n");
    }
    return t.at;
}

/* put_kb writes one /proc/meminfo line: the key left in 16 columns and the
 * value right in 8, then " kB", Linux's layout. */
static void put_kb(struct text *t, const char *key, uint64_t pages) {
    put(t, "%-16s%8llu kB\n", key, (unsigned long long)pages * 4u);
}

/* `/proc/meminfo`: the lines programs read (MemTotal, MemFree,
 * MemAvailable, swap). Cached is the filesystem's cache (`kernel/filecache.h`),
 * and what of it nobody uses counts as available: it is given back when a
 * program wants the memory. Dirty is what waits in the block caches to be
 * written. Buffers is 0. Areas and the pool for contiguous ones are minikern's
 * own; the pool is set aside, so it is not in MemFree. */
/* What is changed in memory and not yet on a disk: the root volume's blocks
 * and every other mounted volume's. */
static uint64_t dirty_bytes(void) {
    const struct bcache *root = disk_cache();
    uint64_t held = 0, dirty = 0;
    filepages_sizes(&held, &dirty);
    return (root != NULL ? bcache_dirty_bytes(root) : 0u) + volumes_dirty_bytes() + dirty;
}

/* What the two caches hold of files' contents, and how much of it could be
 * given up at once: the file cache's idle files and the page cache's clean
 * pages. */
static void cache_sizes(uint64_t *cached, uint64_t *idle) {
    uint64_t held = 0, dirty = 0;
    filecache_sizes(cached, idle);
    filepages_sizes(&held, &dirty);
    *cached += held;
    *idle += held - dirty;
}

static uint32_t meminfo_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    uint32_t slots = 0, used = 0;
    uint64_t written = 0, read_back = 0, cached = 0, idle = 0;
    swap_report(&slots, &used, &written, &read_back);
    cache_sizes(&cached, &idle);
    put_kb(&t, "MemTotal:", mem_total_pages());
    put_kb(&t, "MemFree:", mem_free_pages_count());
    put_kb(&t, "MemAvailable:", mem_free_pages_count() + (idle >> 12));
    put_kb(&t, "Buffers:", 0);
    put_kb(&t, "Cached:", cached >> 12);
    put(&t, "%-16s%8llu kB\n", "Dirty:", (unsigned long long)(dirty_bytes() >> 10));
    put_kb(&t, "SwapCached:", 0);
    put_kb(&t, "SwapTotal:", slots);
    put_kb(&t, "SwapFree:", slots - used);
    put_kb(&t, "Areas:", (uint32_t)area_stats().pages);
    put_kb(&t, "ContigTotal:", areas_pool().pages);
    put_kb(&t, "ContigFree:", areas_pool().free);
    return t.at;
}

/* A field of a /proc table: `-` when empty, and a space, tab, newline or
 * backslash in it written as an octal escape (`\040`), as /proc/mounts does
 * — so a label with a space cannot split one field into two. */
static void put_field(struct text *t, const char *s) {
    if (s == NULL || s[0] == '\0') {
        put(t, "-");
        return;
    }
    for (uint32_t i = 0; s[i] != '\0'; i++) {
        char c = s[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\\') {
            put(t, "\\%03o", (unsigned)(uint8_t)c);
        } else {
            put(t, "%c", c);
        }
    }
}

static bool is_boot_volume(const struct volinfo *v, const char *at) {
    return (at != NULL && at[0] == '/' && at[1] == 'b' && at[2] == 'o' && at[3] == 'o' &&
            at[4] == 't' && at[5] == '\0') ||
           (v->label[0] == 'B' && v->label[1] == 'O' && v->label[2] == 'O' && v->label[3] == 'T' &&
            v->label[4] == '\0');
}

static bool is_root_mount(const char *at) {
    return at != NULL && at[0] == '/' && at[1] == '\0';
}

/* One /proc/volumes line: name fstype label uuid bytes mountpoint flags. */
static void put_volume(struct text *t, uint32_t i) {
    const struct volinfo *v = disk_volume_info(i);
    bool ro = false;
    const char *at = volumes_mount_point_of(i, &ro);
    bool boot = is_boot_volume(v, at), root = is_root_mount(at);
    put_field(t, v->name);
    put(t, " %s ", v->fstype);
    put_field(t, v->label);
    put(t, " ");
    put_field(t, v->uuid);
    put(t, " %llu ", (unsigned long long)v->bytes);
    put_field(t, at);
    put(t, " ");
    if (at == NULL && !boot) {
        put(t, "-\n");
        return;
    }
    put(t, "%s%s%s\n", at == NULL ? "" : (ro ? "ro" : "rw"),
        boot ? (at == NULL ? "boot" : ",boot") : "", root ? ",root" : "");
}

/* **Every volume on every disk**, mounted or not: what a storage server
 * offers to mount. Volumes of disks other than the root's are listed with
 * `-` for a mount point until `mount(2)` puts them somewhere. */
static uint32_t volumes_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    for (uint32_t i = 0; i < disk_volume_count(); i++) {
        if (disk_volume_info(i) != NULL) {
            put_volume(&t, i);
        }
    }
    return t.at;
}

/* The XFS volumes besides the root, which the vfs table below does not
 * hold (the volumes table routes them): Linux's form, device first. */
static void put_xfs_volume_mounts(struct text *t) {
    for (uint32_t i = 0; i < disk_volume_count(); i++) {
        const struct volinfo *v = disk_volume_info(i);
        bool ro = false;
        const char *at = volumes_mount_point_of(i, &ro);
        if (v != NULL && at != NULL && !is_root_mount(at) && v->fstype[0] == 'x') {
            put(t, "/dev/%s %s xfs %s 0 0\n", v->name, at, ro ? "ro" : "rw");
        }
    }
}

static uint32_t mounts_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    put(&t, "ROOT / xfs rw 0 0\n");
    put_xfs_volume_mounts(&t);
    for (uint32_t i = 0; i < vfs_count(); i++) {
        const struct vfs_mount *m = vfs_at(i);
        put(&t, "%s %s %s rw 0 0\n", m->ops->name, m->at, m->ops->name);
    }
    return t.at;
}

static uint32_t version_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    put(&t, "minikern version %s (riscv64, rv64gc) #1 SMP\n", utsname_release());
    return t.at;
}

static uint32_t thp_enabled_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    put(&t, "%s\n", uspace_transparent_huge_on() ? "[always] madvise never" : "always madvise [never]");
    return t.at;
}

static uint32_t thp_size_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    put(&t, "2097152\n");
    return t.at;
}

/* The harts that run programs, as a range: "0-3". */
static uint32_t cpu_count(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < smp_hart_count(); i++) {
        const struct smp_hart *h = smp_hart(i);
        n += h != NULL && h->has_sv39 ? 1u : 0u;
    }
    return n;
}

/* How strong a CPU is beside the strongest, 1024: all U74s are alike. Mesa
 * asks, to tell big cores from little ones. */
static uint32_t cpu_capacity_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    put(&t, "1024\n");
    return t.at;
}

static void install_cpu_capacities(void) {
    static char paths[SMP_MAX_HARTS][48];
    for (uint32_t i = 0; i < cpu_count(); i++) {
        (void)kfmt_snprintf(paths[i], sizeof paths[i], "/sys/devices/system/cpu/cpu%u/cpu_capacity", i);
        (void)procfs_add(paths[i], cpu_capacity_file);
    }
}

static uint32_t cpus_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    uint32_t n = cpu_count();
    put(&t, n > 1u ? "0-%u\n" : "0\n", n - 1u);
    return t.at;
}

/* One hart's time in /proc/stat's ticks (1/100 s): user, system, idle. */
struct hart_ticks {
    uint64_t user, system, idle;
};

static struct hart_ticks ticks_of(uint32_t i) {
    uint64_t online = sched_hart_online_ns(i) / 10000000ull;
    uint64_t idle = sched_hart_idle_ns(i) / 10000000ull;
    uint64_t user = trap_user_ns(i) / 10000000ull;
    uint64_t busy = online > idle ? online - idle : 0;
    struct hart_ticks t = {.user = user < busy ? user : busy, .idle = idle};
    t.system = busy - t.user;
    return t;
}

/* "cpu " for the total (n < 0), "cpuN" for a hart. */
static void put_cpu_line(struct text *t, int32_t n, struct hart_ticks k) {
    if (n < 0) {
        put(t, "cpu ");
    } else {
        put(t, "cpu%u", (uint32_t)n);
    }
    put(t, " %llu 0 %llu %llu 0 0 0 0 0 0\n", (unsigned long long)k.user,
        (unsigned long long)k.system, (unsigned long long)k.idle);
}

/* The sum over every hart that runs programs (the S7 monitor does not). */
static struct hart_ticks all_ticks(uint64_t *ctxt) {
    struct hart_ticks sum = {0, 0, 0};
    for (uint32_t i = 0; i < smp_hart_count(); i++) {
        const struct smp_hart *h = smp_hart(i);
        *ctxt += sched_hart_switches(i);
        if (h != NULL && h->has_sv39) {
            struct hart_ticks k = ticks_of(i);
            sum.user += k.user;
            sum.system += k.system;
            sum.idle += k.idle;
        }
    }
    return sum;
}

/* `/proc/stat`: the total and one `cpuN` line per hart that runs programs —
 * user time from the trap path's stamps, idle from the scheduler, system
 * the rest of the time since the hart joined — then the switch and process
 * counts. */
static uint32_t stat_file(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    uint64_t wall = timer_ns() / 10000000ull, ctxt = 0;
    int32_t n = 0;
    put_cpu_line(&t, -1, all_ticks(&ctxt));
    for (uint32_t i = 0; i < smp_hart_count(); i++) {
        const struct smp_hart *h = smp_hart(i);
        if (h != NULL && h->has_sv39) {
            put_cpu_line(&t, n++, ticks_of(i));
        }
    }
    put(&t, "ctxt %llu\nbtime %llu\nprocesses %u\nprocs_running %u\nprocs_blocked 0\n",
        (unsigned long long)ctxt, (unsigned long long)(wallclock_seconds() - wall / 100u),
        uspace_processes_created(), sched_runnable_threads());
    return t.at;
}

/* `/proc/ps/...`: one value per file, a decimal number and a newline, so
 * a shell or the Go coreutils read it without parsing a format. */
static uint32_t one_value(char *out, uint32_t room, uint64_t v) {
    struct text t = {out, room, 0};
    put(&t, "%llu\n", (unsigned long long)v);
    return t.at;
}

static uint32_t ps_pid(char *out, uint32_t room) {
    const struct uproc *p = subject();
    return p != NULL ? one_value(out, room, p->pid) : 0u;
}

static uint32_t ps_ppid(char *out, uint32_t room) {
    const struct uproc *p = subject();
    return p != NULL ? one_value(out, room, p->parent_pid) : 0u;
}

static uint32_t ps_uid(char *out, uint32_t room) {
    const struct uproc *p = subject();
    return p != NULL ? one_value(out, room, p->uid) : 0u;
}

/* The program's name and a newline: `/proc/ps/…/name`. */
static uint32_t ps_name(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    const struct uproc *p = subject();
    if (p != NULL) {
        put(&t, "%s\n", p->name);
    }
    return t.at;
}

static uint32_t ps_memory(char *out, uint32_t room) {
    const struct uproc *p = subject();
    return p != NULL ? one_value(out, room, uspace_resident_bytes(p)) : 0u;
}

/* Whole seconds since the process was made. */
static uint32_t ps_time_alive(char *out, uint32_t room) {
    const struct uproc *p = subject();
    return p != NULL ? one_value(out, room, (timer_ns() - p->started_ns) / 1000000000ull) : 0u;
}

static uint32_t ps_niceness(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    const struct uproc *p = subject();
    if (p != NULL) {
        put(&t, "%d\n", sched_nice_of(p));
    }
    return t.at;
}

static uint32_t ps_fds(char *out, uint32_t room) {
    const struct uproc *p = subject();
    return p != NULL ? one_value(out, room, uspace_open_fds(p)) : 0u;
}

/* The inode numbers of the sockets the process holds, one a line: what
 * `netstat -p` matches against /proc/net. Linux answers that through
 * /proc/<pid>/fd links (`socket:[ino]`), which this procfs has no links
 * for; a socket held on two descriptors is listed twice. */
static uint32_t ps_sockets(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    const struct uproc *p = subject();
    for (uint32_t i = 0; p != NULL && i < FD_MAX; i++) {
        const struct sock *s = p->fds[i] != NULL ? socket_of(p->fds[i]) : NULL;
        if (s != NULL) {
            put(&t, "%u\n", s->ino);
        }
    }
    return t.at;
}

/* Nanoseconds the process has spent in user mode: what `top` shows. */
static uint32_t ps_cpu_ns(char *out, uint32_t room) {
    const struct uproc *p = subject();
    return p != NULL ? one_value(out, room, uspace_user_ns(p)) : 0u;
}

/* "Z" for a process that has exited and not been reaped, "R" otherwise:
 * a process here is running or runnable until it ends. */
static uint32_t ps_state(char *out, uint32_t room) {
    struct text t = {out, room, 0};
    const struct uproc *p = subject();
    if (p != NULL) {
        put(&t, "%s\n", p->zombie ? "Z" : "R");
    }
    return t.at;
}

/* The /proc/ps files and their generators. */
static void install_ps(void) {
    (void)procfs_add("/proc/self/ps/pid", ps_pid);
    (void)procfs_add("/proc/self/ps/ppid", ps_ppid);
    (void)procfs_add("/proc/self/ps/uid", ps_uid);
    (void)procfs_add("/proc/self/ps/name", ps_name);
    (void)procfs_add("/proc/self/ps/state", ps_state);
    (void)procfs_add("/proc/self/ps/memory_bytes", ps_memory);
    (void)procfs_add("/proc/self/ps/time_alive", ps_time_alive);
    (void)procfs_add("/proc/self/ps/niceness", ps_niceness);
    (void)procfs_add("/proc/self/ps/fds_opened", ps_fds);
    (void)procfs_add("/proc/self/ps/sockets", ps_sockets);
    (void)procfs_add("/proc/self/ps/cpu_ns", ps_cpu_ns);
}

/* The device nodes the kernel's own objects answer for, so `stat` and a
 * directory listing see them. */
static void install_device_nodes(void) {
    static const struct {
        const char *path;
        uint32_t major, minor; /* Linux's */
    } devs[] = {{"/dev/null", 1, 3},    {"/dev/zero", 1, 5}, {"/dev/urandom", 1, 9},
                {"/dev/random", 1, 8},  {"/dev/tty", 5, 0},  {"/dev/console", 5, 1},
                {"/dev/ptmx", 5, 2},    {"/dev/virtual/kernel_logger", 1, 11}};
    for (uint32_t i = 0; i < sizeof devs / sizeof devs[0]; i++) {
        (void)synthfs_add_device(devs[i].path, NULL,
                                 synthfs_device_number(devs[i].major, devs[i].minor));
    }
}

/* The die's temperature for the system-information area, from whoever has a
 * sensor: false when there is nothing to believe. */
static bool (*thermometer)(int32_t *millidegrees);

void procfiles_set_thermometer(bool (*read)(int32_t *millidegrees)) {
    thermometer = read;
}

static void copy_text(char *to, uint32_t room, const char *from, uint32_t n) {
    uint32_t i = 0;
    for (; i + 1u < room && i < n && from[i] != '\0'; i++) {
        to[i] = from[i];
    }
    for (; i < room; i++) {
        to[i] = '\0';
    }
}

static void fill_memory_and_load(struct sysinfo_header *h) {
    uint64_t cached = 0, idle = 0;
    cache_sizes(&cached, &idle);
    h->total_kb = (uint64_t)mem_total_pages() * 4u;
    h->free_kb = (uint64_t)mem_free_pages_count() * 4u;
    h->available_kb = h->free_kb + (idle >> 10);
    h->cached_kb = cached >> 10;
    h->dirty_kb = dirty_bytes() >> 10;
    catch_up_load_less(0);
    for (uint32_t i = 0; i < 3u; i++) {
        h->load[i] = loadavg_hundredths(&load.avg, i);
    }
    h->runnable = sched_runnable_threads();
    h->threads = sched_live_threads();
    h->temp_valid = thermometer != NULL && thermometer(&h->temp_millidegrees) ? 1u : 0u;
}

static void fill_cpus(struct sysinfo_header *h, struct sysinfo_cpu *cpus) {
    h->ncpus = 0;
    h->switches = 0;
    for (uint32_t i = 0; i < smp_hart_count(); i++) {
        const struct smp_hart *hart = smp_hart(i);
        h->switches += sched_hart_switches(i);
        if (hart != NULL && hart->has_sv39 && h->ncpus < SYSINFO_CPUS_MAX) {
            struct hart_ticks k = ticks_of(i);
            cpus[h->ncpus++] = (struct sysinfo_cpu){k.user, k.system, k.idle};
        }
    }
}

static void fill_process(struct sysinfo_proc *r, const struct uproc *p, uint64_t now) {
    r->pid = p->pid;
    r->ppid = p->parent_pid;
    r->uid = p->uid;
    r->fds = uspace_open_fds(p);
    r->nice = sched_nice_of(p);
    r->state = p->zombie ? 'Z' : 'R';
    r->memory_bytes = uspace_resident_bytes(p);
    r->alive_s = (now - p->started_ns) / 1000000000ull;
    r->cpu_ns = uspace_user_ns(p);
    copy_text(r->name, sizeof r->name, p->name, UPROC_NAME_MAX);
}

static void fill_processes(struct sysinfo_header *h, struct sysinfo_proc *procs) {
    uint64_t now = timer_ns();
    uint32_t pid;
    h->nprocs = 0;
    for (uint32_t i = 0; (pid = uspace_pid_at(i)) != UINT32_MAX && h->nprocs < SYSINFO_PROCS_MAX; i++) {
        const struct uproc *p = pid != 0 ? uspace_by_pid(pid) : NULL;
        if (p != NULL) {
            fill_process(&procs[h->nprocs++], p, now);
        }
        klock_let_others_in(); /* a process's memory is a walk of its tables: not all of them in one hold */
    }
}

/* The next field of a /proc/mounts line: its length, `*line` moved past it
 * and the space behind it. */
static uint32_t next_field(const char **line, const char **field) {
    uint32_t n = 0;
    *field = *line;
    while ((*line)[n] != '\0' && (*line)[n] != ' ' && (*line)[n] != '\n') {
        n++;
    }
    *line += n + ((*line)[n] == ' ' ? 1u : 0u);
    return n;
}

/* The mounts as records, from the one generator /proc/mounts has: a mount
 * is described in one place. */
static void fill_mounts(struct sysinfo_header *h, struct sysinfo_mount *mounts) {
    static char text[1024];
    uint32_t n = mounts_file(text, sizeof text - 1u);
    const char *line = text, *field;
    text[n] = '\0';
    h->nmounts = 0;
    while (*line != '\0' && h->nmounts < SYSINFO_MOUNTS_MAX) {
        struct sysinfo_mount *m = &mounts[h->nmounts++];
        uint32_t len = next_field(&line, &field);
        copy_text(m->source, sizeof m->source, field, len);
        len = next_field(&line, &field);
        copy_text(m->at, sizeof m->at, field, len);
        len = next_field(&line, &field);
        copy_text(m->type, sizeof m->type, field, len);
        while (*line != '\0' && *line++ != '\n') {
        }
    }
}

/* The picture `/dev/system_info` shows (kernel/sysarea.h). */
static void fill_system_info(struct sysinfo_header *h, const struct sysarea_tables *t) {
    char version[sizeof h->kernel];
    uint32_t n = version_file(version, sizeof version);
    copy_text(h->kernel, sizeof h->kernel, version, n > 0 ? n - 1u : 0u); /* less the newline */
    fill_memory_and_load(h);
    fill_cpus(h, t->cpus);
    fill_processes(h, t->procs);
    fill_mounts(h, t->mounts);
}

void procfiles_install(void) {
    trap_set_user_time_sink(uspace_charge_user_time); /* cpuwhy chains it */
    procfs_set_uid_of(uid_of_pid);
    procfs_set_name_of(name_of_pid);
    install_ps();
    synthfs_set_pids(uspace_pid_at);
    (void)procfs_add("/proc/stat", stat_file);
    (void)procfs_add("/proc/self/maps", maps_file);
    (void)procfs_add_link("/proc/self/exe", exe_link);
    procfs_set_descriptors(fd_target);
    static const struct procfs_threads threads = {thread_name, thread_at};
    procfs_set_threads(&threads);
    (void)procfs_add("/proc/self/status", status_file);
    (void)procfs_add("/proc/self/labels", labels_file);
    (void)procfs_add_writer("/proc/self/labels", labels_mark_self);
    (void)procfs_add("/proc/uptime", uptime_file);
    (void)procfs_add("/proc/kobjects", kobjects_file);
    (void)procfs_add("/proc/loadavg", loadavg_file);
    (void)timer_add_housekeeping_every(sample_load_from_beat, LOADAVG_PERIOD_NS);
    (void)procfs_add("/proc/cpuinfo", cpuinfo_file);
    (void)procfs_add("/proc/meminfo", meminfo_file);
    (void)procfs_add("/proc/mounts", mounts_file);
    (void)procfs_add("/proc/volumes", volumes_file);
    (void)procfs_add("/proc/version", version_file);
    procnet_install();
    netpolicy_install();
    (void)procfs_add("/sys/kernel/mm/transparent_hugepage/enabled", thp_enabled_file);
    (void)procfs_add("/sys/kernel/mm/transparent_hugepage/hpage_pmd_size", thp_size_file);
    (void)procfs_add("/sys/devices/system/cpu/online", cpus_file);
    (void)procfs_add("/sys/devices/system/cpu/possible", cpus_file);
    install_cpu_capacities();
    install_device_nodes();
    if (sysarea_install(fill_system_info) != KERR_OK) {
        kprintf("sysinfo: no " SYSAREA_PATH "\n");
    }
    (void)synthfs_mount();
}
