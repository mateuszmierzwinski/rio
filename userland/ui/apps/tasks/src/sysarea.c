#include "sysarea.h"

#include <string.h>

#include "core/sysinfo.h"

/* Whether a table of `count` records of `each` bytes at `at` lies inside `bytes`, with records
 * at least as long as this reader's `least`. */
static bool table_fits(uint32_t at, uint32_t count, uint32_t each, size_t least, size_t bytes) {
    return each >= least && at <= bytes && (uint64_t)count * each <= bytes - at;
}

static bool header_is_sound(const struct sysinfo_header *h, size_t bytes) {
    if (h->magic != SYSINFO_MAGIC || h->version != SYSINFO_VERSION || (h->changes & 1u) != 0) {
        return false;
    }
    if (h->ncpus > SYSAREA_CPUS || h->nprocs > SYSAREA_PROCESSES || h->nmounts > SYSAREA_MOUNTS) {
        return false;
    }
    return table_fits(h->cpus_at, h->ncpus, h->cpu_bytes, sizeof(struct sysinfo_cpu), bytes) &&
           table_fits(h->procs_at, h->nprocs, h->proc_bytes, sizeof(struct sysinfo_proc), bytes) &&
           table_fits(h->mounts_at, h->nmounts, h->mount_bytes, sizeof(struct sysinfo_mount), bytes);
}

/* A name of the kernel's copied so that it always ends, whatever the area held. */
static void copy_name(char *to, size_t room, const char *from, size_t length) {
    size_t n = length < room - 1u ? length : room - 1u;
    memcpy(to, from, n);
    to[n] = '\0';
}

static void take_the_header(const struct sysinfo_header *h, struct sysarea_picture *p) {
    p->sampled_ns = h->sampled_ns;
    p->switches = h->switches;
    p->total_kb = h->total_kb;
    p->free_kb = h->free_kb;
    p->available_kb = h->available_kb;
    p->cached_kb = h->cached_kb;
    p->dirty_kb = h->dirty_kb;
    memcpy(p->load, h->load, sizeof p->load);
    p->runnable = h->runnable;
    p->threads = h->threads;
    p->temp_millidegrees = h->temp_millidegrees;
    p->temp_valid = h->temp_valid != 0;
    p->ncpus = h->ncpus;
    p->nprocesses = h->nprocs;
    p->nmounts = h->nmounts;
    copy_name(p->kernel, sizeof p->kernel, h->kernel, sizeof h->kernel);
}

static void take_the_cpus(const uint8_t *copy, const struct sysinfo_header *h, struct sysarea_picture *p) {
    for (uint32_t i = 0; i < h->ncpus; i++) {
        struct sysinfo_cpu c;
        memcpy(&c, copy + h->cpus_at + (size_t)i * h->cpu_bytes, sizeof c);
        p->cpu[i].busy = c.user + c.system;
        p->cpu[i].total = c.user + c.system + c.idle;
    }
}

static void take_the_processes(const uint8_t *copy, const struct sysinfo_header *h, struct sysarea_picture *p) {
    for (uint32_t i = 0; i < h->nprocs; i++) {
        struct sysinfo_proc r;
        struct sysarea_process *q = &p->process[i];
        memcpy(&r, copy + h->procs_at + (size_t)i * h->proc_bytes, sizeof r);
        q->pid = r.pid;
        q->ppid = r.ppid;
        q->uid = r.uid;
        q->fds = r.fds;
        q->nice = r.nice;
        q->state = r.state == 'Z' ? 'Z' : 'R';
        q->memory_kb = r.memory_bytes / 1024u;
        q->alive_s = r.alive_s;
        q->cpu_ns = r.cpu_ns;
        copy_name(q->name, sizeof q->name, r.name, sizeof r.name);
    }
}

static void take_the_mounts(const uint8_t *copy, const struct sysinfo_header *h, struct sysarea_picture *p) {
    for (uint32_t i = 0; i < h->nmounts; i++) {
        struct sysinfo_mount m;
        memcpy(&m, copy + h->mounts_at + (size_t)i * h->mount_bytes, sizeof m);
        copy_name(p->mount[i].source, sizeof p->mount[i].source, m.source, sizeof m.source);
        copy_name(p->mount[i].at, sizeof p->mount[i].at, m.at, sizeof m.at);
        copy_name(p->mount[i].type, sizeof p->mount[i].type, m.type, sizeof m.type);
    }
}

bool sysarea_decode(const uint8_t *copy, size_t bytes, struct sysarea_picture *out) {
    struct sysinfo_header h;
    if (copy == NULL || bytes < sizeof h) {
        return false;
    }
    memcpy(&h, copy, sizeof h);
    if (!header_is_sound(&h, bytes)) {
        return false;
    }
    memset(out, 0, sizeof *out);
    take_the_header(&h, out);
    take_the_cpus(copy, &h, out);
    take_the_processes(copy, &h, out);
    take_the_mounts(copy, &h, out);
    return true;
}

/* A share of `whole` in `parts` hundredths or thousandths, never above `parts`. */
static uint32_t share(uint64_t part, uint64_t whole, uint32_t parts) {
    uint64_t s = whole == 0 ? 0 : part * parts / whole;
    return s > parts ? parts : (uint32_t)s;
}

static void cpu_rates(const struct sysarea_picture *before, struct sysarea_picture *now) {
    uint64_t busy = 0, total = 0;
    for (uint32_t i = 0; i < now->ncpus && i < before->ncpus; i++) {
        const struct sysarea_cpu *b = &before->cpu[i];
        struct sysarea_cpu *n = &now->cpu[i];
        if (n->total <= b->total || n->busy < b->busy) {
            continue; /* a hart that joined again, or no time passed on it */
        }
        n->percent = share(n->busy - b->busy, n->total - b->total, 100u);
        busy += n->busy - b->busy;
        total += n->total - b->total;
    }
    now->cpu_percent = share(busy, total, 100u);
}

static const struct sysarea_process *the_same_before(const struct sysarea_picture *before,
                                                     const struct sysarea_process *q) {
    for (uint32_t i = 0; i < before->nprocesses; i++) {
        const struct sysarea_process *b = &before->process[i];
        if (b->pid == q->pid && strcmp(b->name, q->name) == 0) {
            return b;
        }
    }
    return NULL;
}

void sysarea_rates(const struct sysarea_picture *before, struct sysarea_picture *now) {
    uint64_t passed;
    if (before == NULL || now->sampled_ns <= before->sampled_ns) {
        return;
    }
    passed = now->sampled_ns - before->sampled_ns;
    cpu_rates(before, now);
    for (uint32_t i = 0; i < now->nprocesses; i++) {
        struct sysarea_process *q = &now->process[i];
        const struct sysarea_process *b = the_same_before(before, q);
        if (b != NULL && q->cpu_ns >= b->cpu_ns) {
            q->cpu_permille = (uint32_t)((q->cpu_ns - b->cpu_ns) * 1000u / passed);
        }
    }
}

uint64_t sysarea_used_kb(const struct sysarea_picture *p) {
    return p->total_kb > p->available_kb ? p->total_kb - p->available_kb : 0;
}
