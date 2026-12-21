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

/* The same, but every item to the one target address: what a device's FIFO
 * takes. Proved on memory (only the first 8 bytes of `to` change) before the
 * ring is pointed at a device. */
int dmac_copy_into_one_place(phys_t to, phys_t from, uint32_t bytes);

/* ── a ring: a buffer played into a device's FIFO, round and round ───────── */

#define DMAC_RING_ITEM_BYTES 64u
#define DMAC_RING_PERIOD_ITEMS_MAX (1u << 22) /* 4-byte items in one block */

/* A ring, described by its user: the buffer in `periods` equal parts, one list
 * item for each, both in memory the controller can read (and, for the items,
 * write: it writes each back as it passes). 4-byte items into `device`, which
 * does not advance, paced by the device on handshake line `request`. */
struct dmac_ring {
    void *items;      /* periods x DMAC_RING_ITEM_BYTES, the CPU's view */
    phys_t items_at;  /* the same, for the controller; aligned to 64 */
    phys_t buffer_at; /* periods x period_bytes, in one run */
    uint32_t periods;
    uint32_t period_bytes;
    phys_t device;
    uint32_t request;
};

/* Starts it on a channel of its own. KERR_BUSY while one runs, KERR_INVAL for
 * a ring that makes no sense. */
int dmac_ring_start(const struct dmac_ring *r);

/* Polled, more often than a period: 1 in *periods_done when a period has been
 * played since (and its item made valid again, so the ring goes on); KERR_IO
 * when the channel reported an error and stopped. */
int dmac_ring_poll(uint32_t *periods_done);

/* The ring channel's status bits, as they are: for a report. */
uint32_t dmac_ring_status(void);

/* Stops it, and waits until the channel says so. */
int dmac_ring_stop(void);

#endif
