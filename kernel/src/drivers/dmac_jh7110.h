/* dmac_jh7110 — the JH7110's general DMA controller (a DesignWare AXI DMA
 * controller, `starfive,jh7110-axi-dma`), as far as one copy from memory to
 * memory on its first channel: a bus master other than a hart, for the areas'
 * round trip (plan K2.6). Found, switched on and used only by the tests
 * (`minikern.testdev`). Register offsets and fields are the hardware's; no
 * code is Linux's, whose driver is GPL-2.0 only. */
#ifndef MINIKERN_DRIVERS_DMAC_JH7110_H
#define MINIKERN_DRIVERS_DMAC_JH7110_H

#include <stdint.h>

#include "core/fdt.h"
#include "core/types.h"

#define DMAC_COPY_MAX (4u * 1024u) /* one page: what lies in one piece for sure */

/* Finds it, switches its clocks on, takes it out of reset and checks that it
 * answers. KERR_NOENT where there is none. */
int dmac_init(const struct fdt *fdt);

/* Copies bytes (a multiple of 8, up to DMAC_COPY_MAX) between bus addresses
 * aligned to 8, and waits until it is done. KERR_IO when the bus refused one
 * of them. KERR_TIMEDOUT when it did not end: the controller may still write
 * then, so the caller keeps the memory, and no further copy is started. */
int dmac_copy(phys_t to, phys_t from, uint32_t bytes);

#endif
