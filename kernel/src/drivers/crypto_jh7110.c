#include "drivers/crypto_jh7110.h"

#include "arch/riscv/mmu.h"
#include "core/errno.h"
#include "drivers/crg_jh7110.h"

#define NODE_PATH 96u

int crypto_jh7110_init(struct crypto_jh7110 *c, const struct fdt *fdt) {
    char path[NODE_PATH];
    phys_t base = 0;
    uint64_t size = 0;
    volatile uint8_t *regs;
    c->regs = NULL;
    c->model = NULL;
    if (fdt_find_compatible(fdt, "starfive,jh7110-crypto", path, sizeof path) != KERR_OK ||
        fdt_device_reg(fdt, path, 0, &base, &size) != KERR_OK) {
        return KERR_NOENT;
    }
    (void)crg_enable_device(fdt, path); /* its two clocks and its reset, from the node's own properties */
    regs = mmu_map_device(base, size);
    if (regs == NULL) {
        return KERR_NOMEM;
    }
    crypto_jh7110_begin(c, regs);
    return KERR_OK;
}
