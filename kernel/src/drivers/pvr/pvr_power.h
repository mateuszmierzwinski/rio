/* pvr_power — power, clocks and resets of the JH7110's GPU (plan C1.1 to
 * C1.3), in the order in which Linux 7.3.9 with patches/linux/7.3.9/0003 does
 * it on the same board (docs/gpu/jh7110-gpu-hw.md).
 *
 * The core clock is PLL2 divided by 3, as Linux runs it there. The PLL is the
 * display's and the buses' too and is only read. No voltage is touched. */
#ifndef MINIKERN_DRIVERS_PVR_POWER_H
#define MINIKERN_DRIVERS_PVR_POWER_H

#include <stdbool.h>
#include <stdint.h>

#include "core/fdt.h"

/* What PLL2 is divided by for the core's clock, before the first power-on: 2
 * to 7 (anything else: the default, 2). Never 1: PLL2 itself is twice what
 * anybody runs this core at. */
void pvr_power_core_divider(uint32_t divider);

/* Everything on: the registers answer afterwards. A step that fails is said,
 * and what was switched on before it goes off again (but for the power
 * domain). KERR_NODEV on a machine that is not a JH7110. The power domain's
 * 50 ms settle is waited with `wait_until` (an absolute time, a sleep that
 * lets the kernel lock go), or spun when it is NULL. */
int pvr_power_on(const struct fdt *fdt, void (*wait_until)(uint64_t ns));

/* Into reset, and the clocks off. The domain keeps its power. */
void pvr_power_off(void);

/* The core's clock as the generators' registers have it; 0 when off or
 * unknown. */
uint64_t pvr_core_hz(void);

/* Whether this is the boot's first power-on (until the next one begins): the
 * bring-up's lines are said then, and only failures after. A console line is
 * milliseconds under the kernel lock, and six of them made each start of the
 * GPU a 61 ms hold (plan K4). */
bool pvr_power_first(void);

#endif
