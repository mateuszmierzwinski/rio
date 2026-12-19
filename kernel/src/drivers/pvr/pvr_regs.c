/* pvr_regs — see pvr_regs.h. */
#include "drivers/pvr/pvr_regs.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "lib/kfmt.h"

#define RECORD_MAX 8192u /* the largest test of the oracle makes 4688 */

enum kind { READ32, READ64, WRITE32, WRITE64, POLL32, POLL64 };

struct access {
    uint64_t at_us;
    uint64_t value;
    uint64_t want, mask; /* of a poll */
    uint32_t reg;
    uint8_t kind;
    bool late;
};

static struct access record[RECORD_MAX];
static uint32_t used, lost;
static volatile uint8_t *window;

static void barrier(void) {
    __asm__ volatile("fence iorw, iorw" : : : "memory");
}

static void keep(struct access a) {
    if (used == RECORD_MAX) {
        lost++;
        return;
    }
    a.at_us = timer_ns() / 1000u;
    record[used++] = a;
}

int pvr_regs_map(phys_t base, uint64_t size) {
    window = window != NULL ? window : mmu_map_device(base, size);
    return window == NULL ? KERR_NOMEM : KERR_OK;
}

static uint32_t look32(uint32_t reg) {
    uint32_t v = *(volatile uint32_t *)(window + reg);
    barrier();
    return v;
}

uint32_t pvr_read32(uint32_t reg) {
    uint32_t v = look32(reg);
    keep((struct access){.kind = READ32, .reg = reg, .value = v});
    return v;
}

static uint64_t look64(uint32_t reg) {
    uint64_t v = *(volatile uint64_t *)(window + reg);
    barrier();
    return v;
}

uint64_t pvr_read64(uint32_t reg) {
    uint64_t v = look64(reg);
    keep((struct access){.kind = READ64, .reg = reg, .value = v});
    return v;
}

void pvr_write32(uint32_t reg, uint32_t value) {
    keep((struct access){.kind = WRITE32, .reg = reg, .value = value});
    barrier();
    *(volatile uint32_t *)(window + reg) = value;
}

void pvr_write64(uint32_t reg, uint64_t value) {
    keep((struct access){.kind = WRITE64, .reg = reg, .value = value});
    barrier();
    *(volatile uint64_t *)(window + reg) = value;
}

static int poll(struct access a, uint64_t (*look)(uint32_t reg), uint64_t limit_us) {
    uint64_t until = timer_ns() + limit_us * 1000u;
    a.value = look(a.reg);
    while ((a.value & a.mask) != a.want && timer_ns() < until) {
        a.value = look(a.reg);
    }
    a.late = (a.value & a.mask) != a.want;
    keep(a);
    return a.late ? KERR_TIMEDOUT : KERR_OK;
}

static uint64_t look32_wide(uint32_t reg) {
    return look32(reg);
}

int pvr_poll32(uint32_t reg, uint32_t want, uint32_t mask, uint64_t limit_us) {
    return poll((struct access){.kind = POLL32, .reg = reg, .want = want, .mask = mask}, look32_wide, limit_us);
}

int pvr_poll64(uint32_t reg, uint64_t want, uint64_t mask, uint64_t limit_us) {
    return poll((struct access){.kind = POLL64, .reg = reg, .want = want, .mask = mask}, look64, limit_us);
}

/* The last part of a line, as patch 0009 writes it. */
static uint32_t say_values(const struct access *a, char *out, uint32_t room) {
    const int rc = a->late ? -110 : 0;
    switch (a->kind) {
    case POLL32:
        return (uint32_t)kfmt_snprintf(out, room, "want %08x mask %08x got %08x rc %d\n", (uint32_t)a->want,
                                       (uint32_t)a->mask, (uint32_t)a->value, rc);
    case POLL64:
        return (uint32_t)kfmt_snprintf(out, room, "want %016llx mask %016llx got %016llx rc %d\n",
                                       (unsigned long long)a->want, (unsigned long long)a->mask,
                                       (unsigned long long)a->value, rc);
    case READ64:
    case WRITE64:
        return (uint32_t)kfmt_snprintf(out, room, "%016llx\n", (unsigned long long)a->value);
    default:
        return (uint32_t)kfmt_snprintf(out, room, "%08x\n", (uint32_t)a->value);
    }
}

uint32_t pvr_regs_line(uint32_t n, char *out, uint32_t room) {
    static const char *const names[] = {"r32", "r64", "w32", "w64", "p32", "p64"};
    const struct access *a = &record[n < used ? n : 0];
    uint32_t len;
    if (n >= used) {
        return 0;
    }
    len = (uint32_t)kfmt_snprintf(out, room, "%llu.%06llu minikern: rio-reg %s %05x ",
                                  (unsigned long long)(a->at_us / 1000000u),
                                  (unsigned long long)(a->at_us % 1000000u), names[a->kind], a->reg);
    return len + say_values(a, out + len, room - len);
}

uint32_t pvr_regs_lost(void) {
    return lost;
}

void pvr_regs_forget(void) {
    used = 0;
    lost = 0;
}
