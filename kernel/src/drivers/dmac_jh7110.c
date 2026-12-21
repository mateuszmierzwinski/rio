/* dmac_jh7110 — see dmac_jh7110.h. */
#include "drivers/dmac_jh7110.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/klog.h"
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
/* The target address left where it is (DINC, bit 6: 1 is "no change"): what a
 * device's FIFO needs. The bit is the databook's, not in any public text, and
 * `dmac_copy_into_one_place` proves it on memory before a device is pointed at. */
#define CONTROL_TARGET_STAYS (1ull << 6)

/* ── the ring: a channel of its own, a closed list of blocks into a device ── */
#define RING_CHANNEL 1u /* the second; the copies keep the first */
#define RING (0x100u + RING_CHANNEL * 0x100u)
#define RING_SOURCE (RING + 0x00u) /* where it reads now: the ring's position */
#define RING_LIST (RING + 0x28u)  /* where the first list item is */
#define RING_SIGNAL_ENABLE (RING + 0x90u)
#define COPY_SIGNAL_ENABLE (CHANNEL_1 + 0x90u)
#define COMMON_SIGNAL_ENABLE 0x048u
#define CONFIG_INTERRUPTS 2u
#define RING_CONFIG (RING + 0x20u)
#define RING_STATUS_ENABLE (RING + 0x80u)
#define RING_STATUS (RING + 0x88u)
#define RING_STATUS_CLEAR (RING + 0x98u)
#define RING_ON (1u << RING_CHANNEL | 1u << (8u + RING_CHANNEL))
#define RING_OFF (1u << (8u + RING_CHANNEL)) /* the write-enable alone: the bit cleared */
#define RING_STEP_NS 2000000ull

#define STATUS_BLOCK_DONE (1u << 0)

/* A list item's control: 4-byte items both sides, one to a burst (the FIFO is
 * 16 deep, so a burst never meets it full), source going up, target staying,
 * "block done" said, and the item valid. Never "last": the list is closed. */
#define RING_CONTROL (2ull << 8 | 2ull << 11 | CONTROL_TARGET_STAYS | 1ull << 58 | RING_ITEM_VALID)
#define RING_ITEM_VALID (1ull << 63)
#define RING_ITEM_LAST (1ull << 62)
/* Config: list items on both sides (3, 3), memory to a device with the
 * controller pacing (1 at 34:32), the device's handshake in hardware (bit 36
 * clear) on its request line (16:11). */
#define RING_CONFIG_LISTS (3ull << 0 | 3ull << 2)
#define RING_CONFIG_TO_DEVICE (1ull << 32)
#define RING_REQUEST_SHIFT 11u
#define RING_REQUEST_MASK 0x3fu

#define COPY_LIMIT_NS 10000000ull /* a page takes microseconds */

static volatile uint32_t *regs; /* NULL: there is none, or it did not end once */

/* One item of a list, as the controller reads it (64 bytes, aligned to 64). */
struct ring_item {
    uint64_t source;
    uint64_t target;
    uint32_t items; /* less one */
    uint32_t unused;
    uint64_t next;
    uint64_t control;
    uint64_t written_back[3]; /* the controller's, on its way past */
};

_Static_assert(sizeof(struct ring_item) == DMAC_RING_ITEM_BYTES, "a list item is 64 bytes");

/* The ring running (.periods 0 when none), the period it was in when last
 * served, whether it stopped on an error, and how many finished items were
 * found invalid when made valid again (the controller's write-back, counted:
 * nothing public says it clears the bit). All under the kernel lock: the
 * interrupt that serves it is not lockless. */
static struct dmac_ring ring;
static uint64_t ring_control; /* RING_CONTROL, and "last" once winding down */
static uint32_t ring_period;
static bool ring_failed;
static uint32_t found_cleared;
static uint32_t interrupt_source;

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
    if (regs != NULL) {
        return KERR_OK;
    }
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
    interrupt_source = fdt_get_u32(fdt, path, "interrupts", 0);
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

/* One block on the first channel, with the control word given. */
static int copy_with(phys_t to, phys_t from, uint32_t bytes, uint64_t control) {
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
    write64(CONTROL, control);
    __asm__ volatile("fence iorw, iorw" : : : "memory"); /* what is to be copied, first */
    write32(CHANNEL_ENABLE, CHANNEL_1_ON);
    int rc = wait_for_the_end();
    __asm__ volatile("fence iorw, iorw" : : : "memory");
    return rc;
}

int dmac_copy(phys_t to, phys_t from, uint32_t bytes) {
    return copy_with(to, from, bytes, CONTROL_COPY);
}

int dmac_copy_into_one_place(phys_t to, phys_t from, uint32_t bytes) {
    return copy_with(to, from, bytes, CONTROL_COPY | CONTROL_TARGET_STAYS);
}

/* The closed list: item n takes period n into the device, and the last leads
 * back to the first. */
static void lay_out_the_list(const struct dmac_ring *r) {
    struct ring_item *items = r->items;
    for (uint32_t n = 0; n < r->periods; n++) {
        items[n] = (struct ring_item){
            .source = r->buffer_at + (uint64_t)n * r->period_bytes,
            .target = r->device,
            .items = r->period_bytes / 4u - 1u,
            .next = r->items_at + (uint64_t)((n + 1u) % r->periods) * DMAC_RING_ITEM_BYTES,
            .control = ring_control,
        };
    }
}

static bool ring_makes_sense(const struct dmac_ring *r) {
    return r->items != NULL && r->periods >= 2u && r->period_bytes >= 4u &&
           r->period_bytes % 4u == 0 && r->period_bytes / 4u <= DMAC_RING_PERIOD_ITEMS_MAX &&
           r->items_at % DMAC_RING_ITEM_BYTES == 0 && r->buffer_at % 4u == 0 &&
           r->device % 4u == 0 && r->request <= RING_REQUEST_MASK;
}

/* Only the ring's channel may raise the controller's interrupt: the copies
 * are waited for, and the controller's own events are not served. */
static void let_only_the_ring_interrupt(void) {
    write64(COPY_SIGNAL_ENABLE, 0);
    write64(COMMON_SIGNAL_ENABLE, 0);
    write64(RING_SIGNAL_ENABLE, STATUS_BLOCK_DONE | STATUS_ERRORS);
    write32(CONFIG, CONFIG_ENABLE | CONFIG_INTERRUPTS);
}

int dmac_ring_start(const struct dmac_ring *r) {
    if (regs == NULL) {
        return KERR_NODEV;
    }
    if (ring.periods != 0 || !ring_makes_sense(r)) {
        return ring.periods != 0 ? KERR_BUSY : KERR_INVAL;
    }
    ring = *r;
    ring_control = RING_CONTROL;
    ring_period = 0;
    ring_failed = false;
    lay_out_the_list(r);
    write64(RING_STATUS_CLEAR, UINT64_MAX);
    write64(RING_STATUS_ENABLE, STATUS_BLOCK_DONE | STATUS_ERRORS);
    let_only_the_ring_interrupt();
    write64(RING_CONFIG, RING_CONFIG_LISTS | RING_CONFIG_TO_DEVICE |
                             (uint64_t)r->request << RING_REQUEST_SHIFT);
    write64(RING_LIST, r->items_at);
    __asm__ volatile("fence iorw, iorw" : : : "memory"); /* the list, before the channel reads it */
    write32(CHANNEL_ENABLE, RING_ON);
    return KERR_OK;
}

/* A 64-bit register read as two halves, the high one read again until it
 * holds still: the low half may carry into it between the reads. */
static uint64_t read64(uint32_t at) {
    uint32_t high, low;
    do {
        high = read32(at + 4u);
        low = read32(at);
    } while (read32(at + 4u) != high);
    return (uint64_t)high << 32 | low;
}

uint32_t dmac_ring_offset(void) {
    uint64_t bytes = (uint64_t)ring.periods * ring.period_bytes;
    uint64_t at = ring.periods == 0 ? 0 : read64(RING_SOURCE);
    if (at < ring.buffer_at || at > ring.buffer_at + bytes) {
        return 0;
    }
    return (uint32_t)((at - ring.buffer_at) % bytes);
}

/* The controller clears an item's "valid" as it writes it back, and would
 * stop at it the next time round: so a finished item is made valid again. */
static void make_valid_again(uint32_t n) {
    volatile struct ring_item *items = ring.items;
    if ((items[n].control & RING_ITEM_VALID) == 0) {
        found_cleared++;
    }
    items[n].control = ring_control;
}

/* The periods finished since the last look: from the one it was in to the one
 * it is in now. A whole lap between two looks reads as none. */
static uint32_t finish_up_to(uint32_t now) {
    uint32_t done = 0;
    while (ring_period != now) {
        make_valid_again(ring_period);
        ring_period = (ring_period + 1u) % ring.periods;
        done++;
    }
    return done;
}

/* An error stops the channel; its interrupt is silenced so that the line,
 * which stays up until the status is cleared, does not fire for ever. */
static int stop_serving_on_error(uint32_t status) {
    write64(RING_SIGNAL_ENABLE, 0);
    write64(RING_STATUS_CLEAR, UINT64_MAX);
    if (!ring_failed) {
        kprintf("dmac: the ring stopped, status %x\n", status);
    }
    ring_failed = true;
    return KERR_IO;
}

int dmac_ring_serve(uint32_t *periods_done) {
    uint32_t status;
    *periods_done = 0;
    if (ring.periods == 0) {
        return KERR_NOENT;
    }
    status = read32(RING_STATUS);
    if (ring_failed || (status & STATUS_ERRORS) != 0) {
        return stop_serving_on_error(status);
    }
    write64(RING_STATUS_CLEAR, STATUS_BLOCK_DONE);
    *periods_done = finish_up_to(dmac_ring_offset() / ring.period_bytes);
    return KERR_OK;
}

uint32_t dmac_ring_status(void) {
    return regs == NULL ? 0 : read32(RING_STATUS);
}

uint32_t dmac_ring_found_cleared(void) {
    return found_cleared;
}

uint32_t dmac_interrupt(void) {
    return interrupt_source;
}

void dmac_ring_wind_down(void) {
    volatile struct ring_item *items = ring.items;
    if (ring.periods == 0) {
        return;
    }
    ring_control = RING_CONTROL | RING_ITEM_LAST;
    for (uint32_t n = 0; n < ring.periods; n++) {
        items[n].control = ring_control;
    }
    __asm__ volatile("fence iorw, iorw" : : : "memory");
}

bool dmac_ring_running(void) {
    return regs != NULL && ring.periods != 0 && (read32(CHANNEL_ENABLE) & (1u << RING_CHANNEL)) != 0;
}

/* Disabled, for a channel that did not end by itself; given 2 ms. */
static bool disable_the_ring_channel(void) {
    const uint64_t until = timer_ns() + RING_STEP_NS;
    write32(CHANNEL_ENABLE, RING_OFF);
    while ((read32(CHANNEL_ENABLE) & (1u << RING_CHANNEL)) != 0 && timer_ns() < until) {
    }
    return (read32(CHANNEL_ENABLE) & (1u << RING_CHANNEL)) == 0;
}

int dmac_ring_stop(void) {
    bool ended;
    if (ring.periods == 0) {
        return KERR_NOENT;
    }
    write64(RING_SIGNAL_ENABLE, 0);
    ended = !dmac_ring_running();
    if (!ended) {
        ended = disable_the_ring_channel();
        klog_kept("dmac: the ring had not ended by itself; disabling it %s\n", ended ? "did" : "did not");
    }
    write64(RING_STATUS_CLEAR, UINT64_MAX);
    ring.periods = 0;
    if (!ended) {
        kprintf("dmac: the ring's channel did not stop; not used again\n");
        regs = NULL;
        return KERR_TIMEDOUT;
    }
    return KERR_OK;
}
