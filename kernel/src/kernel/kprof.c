#include "kernel/kprof.h"

#include <stdbool.h>

#include "lib/kfmt.h"

#define NOT_COUNTED __attribute__((no_instrument_function))
#define HARTS 8u
#define SLOTS (1u << 14)
#define PROBES 24u
#define A_PAGE 80u

struct slot {
    uint64_t addr, cycles, events;
};

static struct slot table[HARTS][SLOTS];
static struct slot gathered[SLOTS * 2u];
static struct {
    uint64_t last, where;
} at[HARTS];
static uint64_t dropped, hooked;
static uint32_t page;
/* In the image, not the BSS: the hooks run before the BSS is cleared. */
static uint8_t on __attribute__((section(".data"))) = 0;

NOT_COUNTED static inline uint64_t cycles_now(void) {
    uint64_t c;
    __asm__ volatile("rdcycle %0" : "=r"(c));
    return c;
}

NOT_COUNTED static inline uint64_t this_hart(void) {
    uint64_t hart;
    __asm__ volatile("mv %0, tp" : "=r"(hart));
    return hart;
}

NOT_COUNTED static void charge(struct slot *t, uint32_t slots, uint64_t addr, uint64_t cycles, uint64_t events) {
    uint32_t i = (uint32_t)((addr >> 1) * 0x9e3779b97f4a7c15ull >> 40) & (slots - 1u);
    for (uint32_t probe = 0; probe < PROBES; probe++, i = (i + 1u) & (slots - 1u)) {
        if (t[i].addr == addr || t[i].addr == 0u) {
            t[i].addr = addr;
            t[i].cycles += cycles;
            t[i].events += events;
            return;
        }
    }
    dropped++;
}

/* The cycles since this hart's last event go to where it was; from here it is at `next`. */
NOT_COUNTED static inline void an_event(uint64_t next) {
    uint64_t hart, now;
    if (!on) {
        return;
    }
    hart = this_hart();
    if (hart >= HARTS) {
        return;
    }
    now = cycles_now();
    if (at[hart].where != 0u) {
        charge(table[hart], SLOTS, at[hart].where, now - at[hart].last, 1);
    }
    at[hart].where = next;
    at[hart].last = cycles_now(); /* the hook's own cycles are nobody's */
}

NOT_COUNTED void __cyg_profile_func_enter(void *fn, void *site) {
    (void)site;
    hooked = 1;
    an_event((uint64_t)(uintptr_t)fn);
}

NOT_COUNTED void __cyg_profile_func_exit(void *fn, void *site) {
    (void)fn;
    an_event((uint64_t)(uintptr_t)site);
}

NOT_COUNTED static void gather(void) {
    for (uint32_t i = 0; i < SLOTS * 2u; i++) {
        gathered[i].addr = gathered[i].cycles = gathered[i].events = 0;
    }
    for (uint32_t h = 0; h < HARTS; h++) {
        for (uint32_t i = 0; i < SLOTS; i++) {
            if (table[h][i].addr != 0u) {
                charge(gathered, SLOTS * 2u, table[h][i].addr, table[h][i].cycles, table[h][i].events);
            }
        }
    }
}

NOT_COUNTED uint32_t kprof_file(char *out, uint32_t room) {
    uint32_t seen = 0, put = 0;
    if (!hooked) {
        return (uint32_t)kfmt_snprintf(out, room, "this kernel is not built to count (kernel/kprof.h)\n");
    }
    if (page == 0u) {
        put = (uint32_t)kfmt_snprintf(out, room, "dropped %llu\n", (unsigned long long)dropped);
    }
    for (uint32_t i = 0; i < SLOTS * 2u && put + 48u < room; i++) {
        if (gathered[i].addr == 0u) {
            continue;
        }
        if (seen >= page * A_PAGE && seen < (page + 1u) * A_PAGE) {
            put += (uint32_t)kfmt_snprintf(out + put, room - put, "%llx %llu %llu\n", (unsigned long long)gathered[i].addr,
                                           (unsigned long long)gathered[i].cycles, (unsigned long long)gathered[i].events);
        }
        seen++;
    }
    return put;
}

NOT_COUNTED int32_t kprof_write(const char *text, uint32_t n) {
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
    on = 0;
    if (text[0] == '1') {
        for (uint32_t h = 0; h < HARTS; h++) {
            at[h].where = 0;
            for (uint32_t i = 0; i < SLOTS; i++) {
                table[h][i].addr = table[h][i].cycles = table[h][i].events = 0;
            }
        }
        dropped = 0;
        page = 0;
        on = 1;
    } else {
        gather();
    }
    return (int32_t)n;
}
