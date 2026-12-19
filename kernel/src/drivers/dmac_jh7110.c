/* dmac_jh7110 — see dmac_jh7110.h. */
#include "drivers/dmac_jh7110.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "drivers/crg_jh7110.h"

/* The controller's own registers, then 0x100 bytes for each channel. */
#define ID 0x000u
#define CONFIG 0x010u
#define CONFIG_ENABLE 1u
#define CHANNEL_ENABLE 0x018u
#define CHANNEL_1_ON (1u << 0 | 1u << 8) /* the bit, and the bit that lets it be written */

#define CHANNEL_1 0x100u
#define SOURCE (CHANNEL_1 + 0x00u)
#define TARGET (CHANNEL_1 + 0x08u)
#define COUNT (CHANNEL_1 + 0x10u) /* items, less one */
#define CONTROL (CHANNEL_1 + 0x18u)
#define CHANNEL_CONFIG (CHANNEL_1 + 0x20u) /* all 0: one block, memory to memory */
#define STATUS_ENABLE (CHANNEL_1 + 0x80u)
#define STATUS (CHANNEL_1 + 0x88u)
#define STATUS_CLEAR (CHANNEL_1 + 0x98u)

#define STATUS_DONE (1u << 1)
#define STATUS_ERRORS 0x003f7fe0u /* bus errors, then misuse of the registers */

#define ITEM_BYTES 8u
/* Items of 8 bytes on both sides, 16 to a burst, both addresses going up. */
#define CONTROL_COPY (3u << 8 | 3u << 11 | 3u << 14 | 3u << 18)

#define COPY_LIMIT_NS 10000000ull /* a page takes microseconds */

static volatile uint32_t *regs; /* NULL: there is none, or it did not end once */

static void write32(uint32_t at, uint32_t value) {
    regs[at / 4u] = value;
}

static uint32_t read32(uint32_t at) {
    return regs[at / 4u];
}

static void write64(uint32_t at, uint64_t value) {
    write32(at, (uint32_t)value);
    write32(at + 4u, (uint32_t)(value >> 32));
}

int dmac_init(const struct fdt *fdt) {
    char path[64];
    phys_t base = 0;
    uint64_t size = 0;
    int rc = fdt_find_compatible(fdt, "starfive,jh7110-axi-dma", path, sizeof path);
    rc = rc != KERR_OK ? KERR_NOENT : fdt_device_reg(fdt, path, 0, &base, &size);
    rc = rc != KERR_OK ? rc : crg_enable_device(fdt, path);
    if (rc != KERR_OK) {
        return rc;
    }
    regs = mmu_map_device(base, size);
    if (regs == NULL) {
        return KERR_NOMEM;
    }
    write32(CONFIG, CONFIG_ENABLE);
    kprintf("dmac: at %llx, id %x, %s\n", (unsigned long long)base, read32(ID),
            read32(CONFIG) == CONFIG_ENABLE ? "on" : "does not answer");
    if (read32(CONFIG) != CONFIG_ENABLE) {
        regs = NULL;
        return KERR_IO;
    }
    return KERR_OK;
}

static int wait_for_the_end(void) {
    const uint64_t until = timer_ns() + COPY_LIMIT_NS;
    uint32_t status;
    do {
        status = read32(STATUS);
    } while ((status & (STATUS_DONE | STATUS_ERRORS)) == 0 && timer_ns() < until);
    if ((status & STATUS_ERRORS) != 0) {
        kprintf("dmac: refused, status %x\n", status);
        return KERR_IO;
    }
    if ((status & STATUS_DONE) == 0) {
        kprintf("dmac: a copy did not end (status %x); not used again\n", status);
        regs = NULL;
        return KERR_TIMEDOUT;
    }
    return KERR_OK;
}

int dmac_copy(phys_t to, phys_t from, uint32_t bytes) {
    if (regs == NULL) {
        return KERR_NOENT;
    }
    if (bytes == 0 || bytes > DMAC_COPY_MAX || (to | from | bytes) % ITEM_BYTES != 0) {
        return KERR_INVAL;
    }
    write64(STATUS_CLEAR, UINT64_MAX);
    write64(STATUS_ENABLE, STATUS_DONE | STATUS_ERRORS);
    write64(CHANNEL_CONFIG, 0);
    write64(SOURCE, from);
    write64(TARGET, to);
    write32(COUNT, bytes / ITEM_BYTES - 1u);
    write64(CONTROL, CONTROL_COPY);
    __asm__ volatile("fence iorw, iorw" : : : "memory"); /* what is to be copied, first */
    write32(CHANNEL_ENABLE, CHANNEL_1_ON);
    int rc = wait_for_the_end();
    __asm__ volatile("fence iorw, iorw" : : : "memory");
    return rc;
}
