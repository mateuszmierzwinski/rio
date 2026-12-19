/* pvr_regs — see pvr_regs.h. */
#include "drivers/pvr/pvr_regs.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "lib/kfmt.h"

#define RECORD_MAX 8192u /* the largest test of the oracle makes 4688 */

enum kind { READ32, READ64, WRITE32, WRITE64, POLL32 };

struct access {
    uint64_t at_us;
    uint64_t value;
    uint32_t reg;
    uint32_t want, mask; /* of a poll */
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

uint64_t pvr_read64(uint32_t reg) {
    uint64_t v = *(volatile uint64_t *)(window + reg);
    barrier();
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

int pvr_poll32(uint32_t reg, uint32_t want, uint32_t mask, uint64_t limit_us) {
    uint64_t until = timer_ns() + limit_us * 1000u;
    uint32_t v = look32(reg);
    while ((v & mask) != want && timer_ns() < until) {
        v = look32(reg);
    }
    keep((struct access){.kind = POLL32, .reg = reg, .value = v, .want = want, .mask = mask,
                         .late = (v & mask) != want});
    return (v & mask) == want ? KERR_OK : KERR_TIMEDOUT;
}

uint32_t pvr_regs_line(uint32_t n, char *out, uint32_t room) {
    static const char *const names[] = {"r32", "r64", "w32", "w64", "p32"};
    const struct access *a = &record[n < used ? n : 0];
    uint32_t len;
    if (n >= used) {
        return 0;
    }
    len = (uint32_t)kfmt_snprintf(out, room, "%llu.%06llu minikern: rio-reg %s %05x ",
                                  (unsigned long long)(a->at_us / 1000000u),
                                  (unsigned long long)(a->at_us % 1000000u), names[a->kind], a->reg);
    if (a->kind == POLL32) {
        return len + (uint32_t)kfmt_snprintf(out + len, room - len, "want %08x mask %08x got %08x rc %d\n",
                                             a->want, a->mask, (uint32_t)a->value, a->late ? -110 : 0);
    }
    return len + (uint32_t)kfmt_snprintf(out + len, room - len,
                                         a->kind == READ64 || a->kind == WRITE64 ? "%016llx\n" : "%08llx\n",
                                         (unsigned long long)a->value);
}

uint32_t pvr_regs_lost(void) {
    return lost;
}

void pvr_regs_forget(void) {
    used = 0;
    lost = 0;
}
