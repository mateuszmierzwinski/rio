#include "kernel/pcsample.h"

#include "core/vma.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

#define SAMPLES (1u << 18)
#define A_PAGE 64u

struct sample {
    uint64_t pc;
    uint32_t pid; /* 0: the kernel's own threads */
    uint32_t tid; /* bit 31: the kernel was interrupted */
};

static struct sample samples[SAMPLES];
static uint32_t taken, lost, page;
static uint8_t on;

void pcsample_take(uint64_t pc, bool from_user) {
    uint32_t at;
    const struct uproc *p;
    if (!__atomic_load_n(&on, __ATOMIC_RELAXED)) {
        return;
    }
    at = __atomic_fetch_add(&taken, 1u, __ATOMIC_RELAXED);
    if (at >= SAMPLES) {
        __atomic_fetch_add(&lost, 1u, __ATOMIC_RELAXED);
        return;
    }
    p = sched_current_proc();
    samples[at].pc = pc;
    samples[at].pid = p != NULL ? p->pid : 0u;
    samples[at].tid = (uint32_t)sched_current_tid() | (from_user ? 0u : 0x80000000u);
}

/* One sample's line: its mapping looked up now, in the process as it is. */
static uint32_t put_sample(char *out, uint32_t room, const struct sample *s) {
    const struct uproc *p = s->pid != 0u ? uspace_by_pid(s->pid) : NULL;
    const struct vma *v = p != NULL ? vma_find(&p->vmas, s->pc) : NULL;
    uint32_t tid = s->tid & 0x7fffffffu;
    if ((s->tid & 0x80000000u) != 0u) {
        return (uint32_t)kfmt_snprintf(out, room, "%u %u %llx k 0 0\n", s->pid, tid, (unsigned long long)s->pc);
    }
    if (v == NULL) {
        return (uint32_t)kfmt_snprintf(out, room, "%u %u %llx ? 0 0\n", s->pid, tid, (unsigned long long)s->pc);
    }
    return (uint32_t)kfmt_snprintf(out, room, "%u %u %llx %c %llx %llx\n", s->pid, tid, (unsigned long long)s->pc,
                                   v->file != NULL ? 'f' : 'a',
                                   (unsigned long long)(s->pc - v->start + (v->file != NULL ? v->offset : 0u)),
                                   (unsigned long long)(v->file != NULL ? (uint64_t)(uintptr_t)v->file : v->start));
}

uint32_t pcsample_file(char *out, uint32_t room) {
    uint32_t have = __atomic_load_n(&taken, __ATOMIC_RELAXED), at = 0;
    have = have < SAMPLES ? have : SAMPLES;
    if (page == 0u) {
        at = (uint32_t)kfmt_snprintf(out, room, "samples %u lost %u\n", have, __atomic_load_n(&lost, __ATOMIC_RELAXED));
    }
    for (uint32_t i = page * A_PAGE; i < have && i < (page + 1u) * A_PAGE && at + 64u < room; i++) {
        at += put_sample(out + at, room - at, &samples[i]);
    }
    return at;
}

int32_t pcsample_write(const char *text, uint32_t n) {
    uint32_t number = 0;
    if (n == 0u) {
        return -1;
    }
    if (text[0] == 'p') {
        for (uint32_t i = 1; i < n && text[i] >= '0' && text[i] <= '9'; i++) {
            number = number * 10u + (uint32_t)(text[i] - '0');
        }
        page = number;
        return (int32_t)n;
    }
    if (text[0] == '1') {
        __atomic_store_n(&taken, 0u, __ATOMIC_RELAXED);
        __atomic_store_n(&lost, 0u, __ATOMIC_RELAXED);
        page = 0;
    }
    __atomic_store_n(&on, text[0] == '1' ? 1u : 0u, __ATOMIC_RELEASE);
    return (int32_t)n;
}

