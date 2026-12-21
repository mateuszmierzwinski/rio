/* dmac_jh7110 — the JH7110's general DMA controller (a DesignWare AXI DMA
 * controller, `starfive,jh7110-axi-dma`), as far as one copy from memory to
 * memory on its first channel: a bus master other than a hart, for the areas'
 * round trip (plan K2.6). Found, switched on and used only by the tests
 * (`minikern.testdev`). Register offsets and fields are the hardware's; no
 * code is Linux's, whose driver is GPL-2.0 only. */
#ifndef MINIKERN_DRIVERS_DMAC_JH7110_H
#define MINIKERN_DRIVERS_DMAC_JH7110_H

#include <stdbool.h>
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

/* Serves it: in its interrupt, or polled, at least once a lap. *periods_done
 * is how many periods were played since the last call (their items are made
 * valid again, so the ring goes on). KERR_IO once the channel reported an
 * error: it has stopped, and its interrupt is silenced. */
int dmac_ring_serve(uint32_t *periods_done);

/* Where in the buffer the controller reads now, in bytes. */
uint32_t dmac_ring_offset(void);

/* The ring channel's status bits, as they are: for a report. */
uint32_t dmac_ring_status(void);

/* Finished items found invalid when made valid again: whether the controller
 * clears the bit as it writes an item back (nothing public says). */
uint32_t dmac_ring_found_cleared(void);

/* The controller's interrupt, from the tree; 0 before init. */
uint32_t dmac_interrupt(void);

/* How a ring is stopped (2026-12-21): disabling a running channel was not
 * always obeyed within milliseconds, and suspending it hung the board. So each
 * item is marked the last: the channel ends by itself at the end of the block
 * it is in, or the next one, as a single transfer does. The device must keep
 * taking data until then. */
void dmac_ring_wind_down(void);

/* Whether the ring's channel still runs. */
bool dmac_ring_running(void);

/* Forgets the ring once its channel ended; for one still running, disables it
 * (given 2 ms). KERR_TIMEDOUT when it still runs: the controller may still
 * read the buffer and write the list, so their memory must be kept, and it is
 * not used again. */
int dmac_ring_stop(void);

#endif
