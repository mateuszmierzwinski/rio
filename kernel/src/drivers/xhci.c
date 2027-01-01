#include "drivers/xhci.h"

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/usbevents.h"
#include "core/errno.h"
#include "core/usbdesc.h"
#include "core/usbhub.h"
#include "drivers/pci.h"
#include "kernel/irqwait.h"
#include "kernel/mem.h"

#include <stddef.h>

/* The class code for a USB controller with the XHCI programming interface:
 * serial bus (0x0c), USB (0x03), XHCI (0x30). */
#define XHCI_PCI_CLASS 0x000c0330u
#define XHCI_PCI_CLASS_MASK 0x00ffffffu

/* ── capability registers, at the start of the window ──────────────────── */
#define CAP_CAPLENGTH 0x00u /* byte 0: where the operational registers begin */
#define CAP_HCIVERSION 0x00u /* bits 16-31 of the same word */
#define CAP_HCSPARAMS1 0x04u
#define CAP_HCSPARAMS2 0x08u /* scratchpad buffer count, bits 31:27 and 25:21 */
#define CAP_HCCPARAMS1 0x10u
#define CAP_DBOFF 0x14u   /* the doorbell array, from the window's start */
#define CAP_RTSOFF 0x18u  /* the runtime registers, likewise */

/* ── operational registers, at CAPLENGTH ───────────────────────────────── */
#define OP_USBCMD 0x00u
#define OP_USBSTS 0x04u
#define OP_PAGESIZE 0x08u
#define OP_DNCTRL 0x14u
#define OP_CRCR 0x18u
#define OP_DCBAAP 0x30u
#define OP_CONFIG 0x38u
/* Each port has four words, starting here. */
#define OP_PORTSC(n) (0x400u + ((n) - 1u) * 0x10u)

#define USBCMD_RS (1u << 0)    /* run */
#define USBCMD_HCRST (1u << 1) /* host controller reset */
#define USBCMD_INTE (1u << 2)

#define USBSTS_HCH (1u << 0)  /* halted */
#define USBSTS_CNR (1u << 11) /* controller not ready */

#define PORTSC_CCS (1u << 0) /* a device is connected */
#define PORTSC_PED (1u << 1) /* the port is enabled */
#define PORTSC_PR (1u << 4)  /* reset in progress */
#define PORTSC_PP (1u << 9)  /* port power */
#define PORTSC_CSC (1u << 17)
#define PORTSC_PRC (1u << 21)
/* **Write-1-to-clear bits in a read-modify-write register.** PORTSC mixes
 * ordinary control bits with change bits that clear when written as one, so
 * a plain read-modify-write of the whole word acknowledges changes the
 * driver never looked at. Every write masks them off. */
#define PORTSC_CHANGE_BITS 0x00fe0000u
/* **The bits a write may carry back**: power, the indicator and the wake
 * enables. PED is write-one-to-*clear* — writing a read value back with it
 * set disables the port — and the change bits are write-one-to-clear too.
 * Every write starts from `portsc_neutral`, never from the value read: the
 * reset's own acknowledgement wrote PED back and switched off the port it had
 * just enabled, which was "connected, speed 3, Polling, not enabled". */
#define PORTSC_PRESERVE ((1u << 9) | (3u << 14) | (7u << 25))

/* ── runtime registers ─────────────────────────────────────────────────── */
#define RT_MFINDEX 0x00u /* the microframe index: bits 0-2 the microframe, 3-13 the frame */
#define RT_IMAN 0x20u /* interrupter 0's management */
#define RT_IMOD 0x24u
#define RT_ERSTSZ 0x28u
#define RT_ERSTBA 0x30u
#define RT_ERDP 0x38u

/* **The context size, which is not a constant.** `HCCPARAMS1` bit 2 says
 * whether slot and endpoint contexts are 32 or 64 bytes, and a driver that
 * assumes the smaller one on a controller using the larger writes every
 * field of the endpoint context into the middle of the slot context. The
 * symptom is an Address Device command that fails with a context-parameter
 * error, which says nothing about why. */
#define HCCPARAMS1_CSZ (1u << 2)
/* Where the extended capabilities begin, in 32-bit words from the window's
 * start. This is how a controller says which of its ports are USB2 and which
 * are USB3 — a question that cannot be answered by looking at a port,
 * because a connector's two logical ports differ in how they must be reset
 * and a SuperSpeed port left in Polling looks exactly like a broken one. */
#define HCCPARAMS1_XECP(v) (((v) >> 16) & 0xffffu)
#define XECP_SUPPORTED_PROTOCOL 2u
/* A warm reset, which is bit 31 and is the one a USB3 port stuck in Polling
 * needs; the hot reset at bit 4 does not retrain a SuperSpeed link. */
#define PORTSC_WPR (1u << 31)

/* TRB types, from the specification's table. */
#define TRB_NORMAL 1u
#define TRB_SETUP 2u
#define TRB_DATA 3u
#define TRB_STATUS 4u
#define TRB_LINK 6u
#define TRB_ENABLE_SLOT 9u
#define TRB_ADDRESS_DEVICE 11u
#define TRB_CONFIGURE_ENDPOINT 12u
#define TRB_EVALUATE_CONTEXT 13u
#define TRB_RESET_ENDPOINT 14u
#define TRB_STOP_ENDPOINT 15u
#define TRB_SET_TR_DEQUEUE 16u
#define TRB_EVENT_TRANSFER 32u
#define TRB_EVENT_COMMAND 33u
#define TRB_EVENT_PORT 34u

#define TRB_TYPE(c) (((c) >> 10) & 0x3fu)
#define TRB_SET_TYPE(t) ((uint32_t)(t) << 10)
#define TRB_CYCLE (1u << 0)
#define TRB_IOC (1u << 5)   /* interrupt on completion: without it, no event */
#define TRB_IDT (1u << 6)   /* immediate data: the setup bytes are in the TRB */
#define TRB_SLOT(id) ((uint32_t)(id) << 24)
#define TRB_BSR (1u << 9) /* Address Device: block SET_ADDRESS, the slot only enabled */
#define TRB_ENDPOINT(dci) ((uint32_t)(dci) << 16)
#define COMPLETION_CODE(status) (((status) >> 24) & 0xffu)
#define COMPLETION_SUCCESS 1u
#define COMPLETION_BABBLE 3u /* the device sent more than it was asked for */
#define COMPLETION_TRANSACTION 4u /* no answer, or a damaged one */
#define COMPLETION_STALL 6u
#define COMPLETION_SHORT_PACKET 13u

/* How long a command or transfer may take before the driver gives up. The
 * specification's own limit for a command is 5 seconds; a control transfer
 * to a device that is present is milliseconds. */
#define EVENT_TIMEOUT_NS 2000000000ull
#define BULK_TIMEOUT_NS 30000000000ull /* a disk command: what SCSI allows one */

/* How long the controller may take to come out of reset. The specification
 * allows 500 ms for `CNR` to clear; anything past that is a controller that
 * is not going to answer. */
#define READY_TIMEOUT_NS 1000000000ull
#define RESET_TIMEOUT_NS 1000000000ull
/* A port reset is specified as 50 ms of signalling; twice that is generous
 * and still bounded. */
#define PORT_RESET_TIMEOUT_NS 200000000ull
/* How long ports are given to settle after the controller starts running.
 * The specification's figure is 20 ms; ten times that costs a fifth of a
 * second once per boot and removes a whole class of "it works on the second
 * try" from the port path. */
#define PORT_SETTLE_NS 200000000ull
/* After Address Device, before the first request to the new address. */
#define ADDRESS_SETTLE_NS 10000000ull

/* Ring sizes, in entries of 16 bytes. One page each, which is the unit this
 * kernel allocates in and far more than the few commands this driver issues. */
#define RING_ENTRIES 256u

/* A transfer, command or event block: four words, the fourth carrying the
 * type and the cycle bit. */
struct trb {
    uint64_t parameter;
    uint32_t status;
    uint32_t control;
};

/* An event-ring segment table entry. */
struct erst_entry {
    uint64_t base;
    uint32_t size;
    uint32_t reserved;
};

static struct {
    struct pci_device pci;
    volatile uint8_t *cap;   /* the window's start */
    volatile uint8_t *op;    /* the operational registers */
    volatile uint8_t *rt;    /* the runtime registers */
    volatile uint32_t *db;   /* the doorbell array */
    uint32_t ports;
    uint32_t slots;
    uint32_t version;
    /* The device-context base address array: the controller reads a slot's
     * context pointer from here, so it is the controller's view of what
     * devices exist. */
    uint64_t *dcbaa;
    struct trb *command_ring;
    phys_t command_ring_phys;
    struct trb *event_ring;
    struct erst_entry *erst;
    uint32_t command_index;
    uint32_t event_index;
    bool command_cycle;
    bool event_cycle;
    bool running;
    /* 32 or 64, from `HCCPARAMS1`. */
    uint32_t context_bytes;
    phys_t event_ring_phys;
    /* The USB major version of each port, one-based, from the Supported
     * Protocol capability. 0 means the controller did not say. */
    uint8_t port_major[32];
    bool trace_ports;
    /* The VL805's own USB 2.0 hub, on firmware before 0x0138c0, times its
     * translator's frame end wrong (vl805_hub_tt_timing). */
    bool vl805_tt_timing;
} xhci;

static uint32_t rd32(volatile uint8_t *at, uint32_t off) {
    return *(volatile uint32_t *)(at + off);
}

static void wr32(volatile uint8_t *at, uint32_t off, uint32_t v) {
    *(volatile uint32_t *)(at + off) = v;
}

/* A 64-bit operational register, written as two 32-bit halves.
 *
 * **Low half last is not optional.** Several of these registers act on the
 * write to their low half — `CRCR` takes the ring pointer then, and `ERDP`
 * acknowledges events — so writing the low half first makes the controller
 * act on a pointer whose top 32 bits are still the previous value. */
/* **Low dword first, then high**, as the specification orders it. The VL805
 * commits a 64-bit register when its high half is written: written the other
 * way round, every ring pointer was committed as {old low = 0, high} —
 * address 0 — so the controller ran, took commands and posted every event
 * somewhere else. Control: the old order, same image, no completion. */
static void wr64(volatile uint8_t *at, uint32_t off, uint64_t v) {
    wr32(at, off, (uint32_t)v);
    wr32(at, off + 4u, (uint32_t)(v >> 32));
}

/* Defined with the ring machinery below; the port code needs it, because a
 * driver must service the event ring even when it is not waiting on it. */
static int next_event(struct trb *out);

/* ── bringing the controller up ─────────────────────────────────────────── */

/* One page of DMA memory, with both views kept.
 *
 * **The controller needs the bus address and this kernel needs the mapped
 * one**, and since the kernel moved to its own half of the address space
 * those are different numbers. Handing a kernel address to a device makes it
 * read memory nobody owns; `nvme.c` paid for this lesson already. */
static void *dma_page(phys_t *phys_out) {
    phys_t phys = 0;
    if (mem_alloc_pages(1, 1, &phys) != KERR_OK) {
        return NULL;
    }
    *phys_out = phys;
    /* **Zeroed**: the allocator promises nothing about a frame's contents,
     * and a ring or context with a stale cycle bit or pointer in it is one
     * the controller acts on. */
    for (uint32_t i = 0; i < 4096u / 8u; i++) {
        ((volatile uint64_t *)mmu_phys_to_virt(phys))[i] = 0;
    }
    return mmu_phys_to_virt(phys);
}

/* Waits for a status bit to clear. */
static int wait_until_clear(uint32_t off, uint32_t bit, uint64_t limit_ns) {
    uint64_t until = timer_ns() + limit_ns;
    while (timer_ns() < until) {
        if ((rd32(xhci.op, off) & bit) == 0) {
            return KERR_OK;
        }
    }
    return KERR_TIMEDOUT;
}

/* Resets the controller and waits for it to be ready.
 *
 * The order matters: the controller must be **halted** before it is reset,
 * because resetting a running controller is undefined and in practice
 * leaves it in a state where nothing afterwards completes. */
static int reset_the_controller(void) {
    int rc;
    wr32(xhci.op, OP_USBCMD, 0);
    rc = wait_until_clear(OP_USBSTS, 0u, 0u); /* a no-op read, to order the write */
    (void)rc;
    {
        uint64_t until = timer_ns() + RESET_TIMEOUT_NS;
        while ((rd32(xhci.op, OP_USBSTS) & USBSTS_HCH) == 0 && timer_ns() < until) {
        }
        if ((rd32(xhci.op, OP_USBSTS) & USBSTS_HCH) == 0) {
            return KERR_TIMEDOUT; /* it would not halt */
        }
    }
    wr32(xhci.op, OP_USBCMD, USBCMD_HCRST);
    rc = wait_until_clear(OP_USBCMD, USBCMD_HCRST, RESET_TIMEOUT_NS);
    if (rc != KERR_OK) {
        return rc;
    }
    /* `CNR` is the controller saying "do not write my registers yet". A
     * driver that configured through this window would have its writes
     * discarded, and nothing would report it. */
    return wait_until_clear(OP_USBSTS, USBSTS_CNR, READY_TIMEOUT_NS);
}

/* **Scratchpad pages, when the controller asks for them** (HCSPARAMS2): its
 * own working memory, handed over through entry 0 of the context array. A
 * controller that wants them and is given none may run, report ports, and
 * then never complete a command — the first build gave none. */
static int give_the_scratchpads(void) {
    uint32_t p2 = rd32(xhci.cap, CAP_HCSPARAMS2);
    uint32_t count = (((p2 >> 21) & 0x1fu) << 5) | ((p2 >> 27) & 0x1fu);
    phys_t array_phys = 0;
    uint64_t *array;
    kprintf("xhci: %u scratchpad pages asked for\n", count);
    if (count == 0u) {
        return KERR_OK;
    }
    array = dma_page(&array_phys);
    if (array == NULL || count > 4096u / sizeof(uint64_t)) {
        return KERR_NOMEM;
    }
    for (uint32_t i = 0; i < count; i++) {
        phys_t page = 0;
        if (dma_page(&page) == NULL) {
            return KERR_NOMEM;
        }
        array[i] = page;
    }
    xhci.dcbaa[0] = array_phys;
    return KERR_OK;
}

/* The command ring, the event ring and the context array. */
static int build_the_rings(void) {
    phys_t dcbaa_phys = 0, cmd_phys = 0, event_phys = 0, erst_phys = 0;
    xhci.dcbaa = dma_page(&dcbaa_phys);
    xhci.command_ring = dma_page(&cmd_phys);
    xhci.event_ring = dma_page(&event_phys);
    xhci.erst = dma_page(&erst_phys);
    if (xhci.dcbaa == NULL || xhci.command_ring == NULL || xhci.event_ring == NULL ||
        xhci.erst == NULL) {
        return KERR_NOMEM;
    }
    /* How many slots the controller may use. It must be told, or it accepts
     * no device at all — the register defaults to zero. */
    wr32(xhci.op, OP_CONFIG, xhci.slots);
    if (give_the_scratchpads() != KERR_OK) {
        return KERR_NOMEM;
    }
    wr64(xhci.op, OP_DCBAAP, dcbaa_phys);
    /* The command ring's pointer, with the cycle bit: the controller and the
     * driver agree on whose turn an entry is by that bit, and starting them
     * disagreeing means the controller sees an empty ring for ever. */
    xhci.command_cycle = true;
    xhci.command_index = 0;
    xhci.command_ring_phys = cmd_phys;
    wr64(xhci.op, OP_CRCR, cmd_phys | 1u);
    /* One event-ring segment, described by the table the controller reads. */
    xhci.event_ring_phys = event_phys;
    xhci.erst[0].base = event_phys;
    xhci.erst[0].size = RING_ENTRIES;
    xhci.event_cycle = true;
    xhci.event_index = 0;
    /* **Fenced before the controller is told where any of it is.** The rings
     * were written by this hart and are read by a device; `fence w, w` is
     * the idiom `virtio.c` and `dwmac.c` use for exactly that, and without
     * it the controller may read a ring that is still in a store buffer. */
    __asm__ volatile("fence w, w" : : : "memory");
    wr32(xhci.rt, RT_ERSTSZ, 1u);
    /* **The dequeue pointer before the table base.** Writing the base makes
     * the controller read the table, so a dequeue pointer written afterwards
     * is a pointer it has already used the old value of. */
    wr64(xhci.rt, RT_ERDP, event_phys);
    wr64(xhci.rt, RT_ERSTBA, erst_phys);
    return KERR_OK;
}

/* Walks the extended capabilities and records which USB version each port
 * speaks.
 *
 * **Read rather than guessed.** The board shows one port connected, at
 * "speed 3", stuck in Polling — and whether that is a USB2 port that failed
 * to reset or a USB3 port whose link is training changes both the diagnosis
 * and the remedy. The controller publishes the answer, so it is read: each
 * Supported Protocol capability names a first port, a count and a version. */
static void learn_the_port_versions(void) {
    uint32_t at = HCCPARAMS1_XECP(rd32(xhci.cap, CAP_HCCPARAMS1)) * 4u;
    for (uint32_t guard = 0; guard < 64u && at != 0; guard++) {
        uint32_t word0 = rd32(xhci.cap, at);
        uint32_t id = word0 & 0xffu;
        uint32_t next = ((word0 >> 8) & 0xffu) * 4u;
        if (id == XECP_SUPPORTED_PROTOCOL) {
            uint32_t word2 = rd32(xhci.cap, at + 8u);
            uint32_t first = word2 & 0xffu;
            uint32_t count = (word2 >> 8) & 0xffu;
            uint32_t major = (word0 >> 24) & 0xffu;
            kprintf("xhci: ports %u..%u speak USB %u (%.4s)\n", first, first + count - 1u, major,
                    (const char *)&xhci.cap[at + 4u]);
            for (uint32_t n = first; n < first + count && n <= 32u; n++) {
                xhci.port_major[n - 1u] = (uint8_t)major;
            }
        }
        if (next == 0) {
            return;
        }
        at += next;
    }
}

/* VIA's VL805 and the firmware word it keeps at PCI configuration offset
 * 0x50. Firmware before 0x0138c0 has an internal hub whose translator works
 * out the time left before the next start of frame wrongly, so a full-speed
 * transaction it forwards late collides with the start of frame (the
 * Raspberry Pi kernel's account of it, which our board's 0x00013726 is
 * older than). */
#define VL805_VENDOR 0x1106u
#define VL805_DEVICE 0x3483u
#define VL805_FW_OFFSET 0x50u
#define VL805_FW_TT_FIXED 0x0138c0u

static void learn_the_vl805_firmware(void) {
    uint32_t fw;
    if (xhci.pci.vendor != VL805_VENDOR || xhci.pci.device != VL805_DEVICE) {
        return;
    }
    fw = pci_config_read32(&xhci.pci, VL805_FW_OFFSET);
    xhci.vl805_tt_timing = fw < VL805_FW_TT_FIXED;
    kprintf("xhci: VL805 firmware %08x%s\n", fw,
            xhci.vl805_tt_timing ? ": its hub's translator needs the frame timing kept" : "");
}

int xhci_init(void) {
    uint32_t caplength, hcsparams1;
    int rc = pci_find_class(XHCI_PCI_CLASS, XHCI_PCI_CLASS_MASK, &xhci.pci);
    if (rc != KERR_OK) {
        return rc;
    }
    xhci.cap = xhci.pci.bar0_virt;
    if (xhci.cap == NULL) {
        return KERR_NOMEM;
    }
    /* The first word carries the capability-register length in its low byte
     * and the interface version above it. A window that is mapped but not
     * reachable reads all-ones here, which is not a plausible length. */
    caplength = rd32(xhci.cap, CAP_CAPLENGTH) & 0xffu;
    xhci.version = (rd32(xhci.cap, CAP_HCIVERSION) >> 16) & 0xffffu;
    if (caplength < 0x20u || caplength > 0x100u) {
        kprintf("xhci: implausible capability length %u — the window is wrong\n", caplength);
        return KERR_IO;
    }
    hcsparams1 = rd32(xhci.cap, CAP_HCSPARAMS1);
    xhci.context_bytes = (rd32(xhci.cap, CAP_HCCPARAMS1) & HCCPARAMS1_CSZ) != 0 ? 64u : 32u;
    xhci.slots = hcsparams1 & 0xffu;
    xhci.ports = (hcsparams1 >> 24) & 0xffu;
    xhci.op = xhci.cap + caplength;
    xhci.rt = xhci.cap + (rd32(xhci.cap, CAP_RTSOFF) & ~0x1fu);
    xhci.db = (volatile uint32_t *)(xhci.cap + (rd32(xhci.cap, CAP_DBOFF) & ~0x3u));
    learn_the_port_versions();
    learn_the_vl805_firmware();
    rc = reset_the_controller();
    if (rc != KERR_OK) {
        kprintf("xhci: the controller would not reset (rc %d)\n", rc);
        return rc;
    }
    rc = build_the_rings();
    if (rc != KERR_OK) {
        return rc;
    }
    wr32(xhci.op, OP_USBCMD, USBCMD_RS);
    {
        /* Running means `HCH` clear. Checked rather than assumed, because
         * everything after this waits on a controller that may never have
         * started. */
        uint64_t until = timer_ns() + READY_TIMEOUT_NS;
        while ((rd32(xhci.op, OP_USBSTS) & USBSTS_HCH) != 0 && timer_ns() < until) {
        }
        xhci.running = (rd32(xhci.op, OP_USBSTS) & USBSTS_HCH) == 0;
    }
    if (xhci.running) {
        /* **Ports are not ready the instant the controller runs.** The
         * specification allows them time to settle after `USBCMD.RS`, and
         * resetting one immediately is how a connected high-speed device
         * ends up acknowledged, reset, and still not enabled — which is
         * what the board showed before this wait existed. */
        uint64_t until = timer_ns() + PORT_SETTLE_NS;
        while (timer_ns() < until) {
        }
    }
    return xhci.running ? KERR_OK : KERR_TIMEDOUT;
}

void xhci_describe(uint32_t *version, uint32_t *ports, uint32_t *slots) {
    *version = xhci.version;
    *ports = xhci.ports;
    *slots = xhci.slots;
}

uint32_t xhci_context_bytes(void) {
    return xhci.context_bytes;
}

void xhci_trace_ports(bool on) {
    xhci.trace_ports = on;
}

/* Which USB major version port `n` speaks, from the controller's Supported
 * Protocol capability. A USB2 and a USB3 port must be reset differently, and
 * nothing about a port's own register says which it is. */
static uint8_t xhci_port_major(uint32_t n) {
    return n > 0 && n <= 32u ? xhci.port_major[n - 1u] : 0;
}


static void forget_the_devices(void);
static void bus_take(void);
static void bus_give(void);

/* **The hot-plug look stays out while the controller is restarted** (2027-01-01). A restored kernel
 * restarts the controller and enumerates as a boot does, and the watcher thread, which a boot starts only
 * after that and a restore finds alive, enumerated the same ports at the same moment: each reset the port
 * the other was speaking to, requests got no answer, and nothing behind the controller came back. Set
 * from the restart until `xhci_enumerate_all` has been through; a look already on the bus is waited for. */
static bool restarting;

int xhci_restart(void) {
    int rc;
    if (xhci.cap == NULL) {
        return KERR_NODEV;
    }
    restarting = true;
    bus_take(); /* a look in flight holds the bus for its whole pass: it ends first */
    bus_give();
    forget_the_devices();
    xhci.running = false;
    rc = xhci_init();
    if (rc == KERR_OK) {
        (void)xhci_scan_ports(); /* each port reset, as the boot does: one that is not enabled has no device to find */
    }
    return rc;
}

bool xhci_running(void) {
    return xhci.running;
}

/* A port's register value with nothing in it a write would act on. */
static uint32_t portsc_neutral(uint32_t sc) {
    return sc & PORTSC_PRESERVE;
}

/* Acknowledges the change bits that are set, and only those.
 *
 * **This is the step the first version left out entirely.** Every write in
 * that version masked the change bits off — which is right for a write whose
 * purpose is something else, since they are write-one-to-clear and a
 * read-modify-write would acknowledge changes the driver never looked at.
 * But it means nothing ever acknowledged them, and a port with its
 * connect-status change still pending does not complete a reset: the board
 * showed a high-speed device connected, powered, and stuck in Polling with
 * the change bit set. */
static void acknowledge_changes(uint32_t n) {
    uint32_t sc = rd32(xhci.op, OP_PORTSC(n));
    uint32_t pending = sc & PORTSC_CHANGE_BITS;
    if (pending != 0) {
        wr32(xhci.op, OP_PORTSC(n), portsc_neutral(sc) | pending);
    }
}

/* Powers a port, resets it, and says whether a device ended up enabled.
 *
 * The order is the specification's and each step matters: power, because an
 * unpowered port reports nothing attached whatever is in it; acknowledge,
 * because a pending change blocks the reset; reset; wait for the reset's own
 * change bit; acknowledge that one alone; and only then read whether the
 * port is enabled. */
static bool reset_one_port_once(uint32_t n) {
    uint32_t sc = rd32(xhci.op, OP_PORTSC(n));
    uint64_t until;
    if ((sc & PORTSC_PP) == 0) {
        wr32(xhci.op, OP_PORTSC(n), portsc_neutral(sc) | PORTSC_PP);
        for (volatile uint32_t i = 0; i < 200000u; i++) {
        }
    }
    acknowledge_changes(n);
    sc = rd32(xhci.op, OP_PORTSC(n));
    if ((sc & PORTSC_CCS) == 0) {
        return false;
    }
    if (xhci.trace_ports) {
        kprintf("xhci: port %u before the reset: %08x\n", n, sc);
    }
    /* **A warm reset for a SuperSpeed port, a hot one otherwise.** Bit 4
     * does not retrain a USB3 link, so a port whose device is connected and
     * whose link is Polling stays there for ever under it — which is exactly
     * what the board showed. */
    wr32(xhci.op, OP_PORTSC(n),
         portsc_neutral(sc) |
             (xhci_port_major(n) >= 3u && ((sc >> 5) & 0xfu) == 7u ? PORTSC_WPR : PORTSC_PR));
    if (xhci.trace_ports) {
        /* **Read straight back.** "The reset was requested" and "the reset
         * bit is set" are different claims, and three board runs have now
         * been spent on the first without ever checking the second. */
        kprintf("xhci: port %u immediately after writing the reset: %08x\n", n,
                rd32(xhci.op, OP_PORTSC(n)));
    }
    until = timer_ns() + PORT_RESET_TIMEOUT_NS;
    while (timer_ns() < until) {
        sc = rd32(xhci.op, OP_PORTSC(n));
        if ((sc & PORTSC_PR) != 0) {
            continue; /* still resetting */
        }
        if ((sc & PORTSC_PRC) != 0) {
            /* The reset's change bit alone, so the next read is about now. */
            wr32(xhci.op, OP_PORTSC(n), portsc_neutral(sc) | PORTSC_PRC);
        }
        /* **Waits for `PED` itself, not for the change bit.** The change bit
         * says the reset finished; it does not say the port came up, and a
         * driver that returned on it read `PED` a moment too early. */
        if ((rd32(xhci.op, OP_PORTSC(n)) & PORTSC_PED) != 0) {
            return true;
        }
    }
    return (rd32(xhci.op, OP_PORTSC(n)) & PORTSC_PED) != 0;
}

/* **Tried more than once.** A port that does not come up on the first reset
 * often does on the second, and a driver that gave up after one would report
 * hardware as broken because it was impatient. Three is enough that a real
 * failure is a real failure. */
/* Takes whatever events are waiting and throws them away.
 *
 * **A driver must service the event ring even when it is not waiting for
 * anything.** The controller posts a Port Status Change event for every
 * transition, and it advances its own producer pointer; the dequeue pointer
 * is the driver's job. Leaving it stale means the controller eventually sees
 * a ring it cannot write to, and it stops reporting — so a port that would
 * have come up on the second attempt never reports that it did. */
/* The events that came while another was waited for, kept in order for the poll (core/usbevents.h):
 * another endpoint's transfer (a mouse's report while a control transfer is in flight), a port's
 * change. Until hot-plug they were thrown away, and any transfer event answered any wait. */
static struct usbevents kept_events;

/* And the other way round: what the poll met that is no pipe of its own (a bulk endpoint's
 * transfer, endpoint 0's), kept for the wait it belongs to. A wait looks here first. */
static struct usbevents kept_for_waits;

/* **Once threads run, a wait lets the kernel lock go** (`xhci_waits_unlocked`): a pen drive takes
 * its time over a write, and a wait that spun with the lock held would stop every other hart for as
 * long. At boot, before there is anybody to give the lock to, it spins as it always did. One
 * operation at a time on the controller then: `xhci_bus` is held from an operation's first TRB to
 * its event. The poll takes no part in that: it only reads events and re-queues its own pipes. */
static bool waits_unlocked;
static struct irqwait_device xhci_bus;

void xhci_waits_unlocked(void) {
    waits_unlocked = true;
}

bool xhci_waits_are_unlocked(void) {
    return waits_unlocked;
}

static void bus_take(void) {
    if (waits_unlocked) {
        irqwait_device_take(&xhci_bus);
    }
}

static void bus_give(void) {
    if (waits_unlocked) {
        irqwait_device_give(&xhci_bus);
    }
}

static struct usbevent as_usbevent(const struct trb *t) {
    return (struct usbevent){.parameter = t->parameter, .status = t->status, .control = t->control};
}

/* Whether the controller has written the next event entry this lap. */
static bool event_waiting(void) {
    volatile struct trb *e = &xhci.event_ring[xhci.event_index];
    return ((e->control & TRB_CYCLE) != 0) == xhci.event_cycle;
}

static void drain_events(void) {
    struct trb ignored;
    usbevents_forget(&kept_events);
    usbevents_forget(&kept_for_waits);
    for (uint32_t i = 0; i < 32u && event_waiting(); i++) {
        if (next_event(&ignored) != KERR_OK) {
            return;
        }
    }
}

static bool reset_one_port(uint32_t n) {
    for (uint32_t attempt = 0; attempt < 3u; attempt++) {
        drain_events();
        if (reset_one_port_once(n)) {
            drain_events();
            return true;
        }
    }
    drain_events();
    return false;
}

/* The decoded fields, so the log states what the register says rather than a
 * conclusion drawn from it. The first version printed "has a device,
 * enabled" for a port whose `PED` was clear and for one with nothing
 * connected at all; both were visible in the hex it printed beside the
 * claim, which is the only reason it was caught. */
static void report_one_port(uint32_t n) {
    uint32_t sc = rd32(xhci.op, OP_PORTSC(n));
    static const char *const link[] = {"U0", "U1", "U2", "U3", "disabled", "rx-detect",
                                       "inactive", "polling", "recovery", "hot-reset",
                                       "compliance", "test"};
    uint32_t pls = (sc >> 5) & 0xfu;
    kprintf("xhci: port %u: %s, %s, speed %u, link %s, portsc %08x\n", n,
            (sc & PORTSC_CCS) != 0 ? "connected" : "empty",
            (sc & PORTSC_PED) != 0 ? "enabled" : "not enabled", (sc >> 10) & 0xfu,
            pls < 12u ? link[pls] : "?", sc);
}

uint32_t xhci_scan_ports(void) {
    uint32_t enabled = 0;
    if (!xhci.running) {
        return 0;
    }
    for (uint32_t n = 1; n <= xhci.ports; n++) {
        bool up = reset_one_port(n);
        if ((rd32(xhci.op, OP_PORTSC(n)) & PORTSC_CCS) != 0) {
            report_one_port(n);
        }
        enabled += up ? 1u : 0u;
    }
    return enabled;
}

/* ── the command ring and the event ring ───────────────────────────────── */

/* Rings the doorbell for a slot. Slot 0 is the command ring's, and any other
 * is a device's, with the endpoint in the low bits. */
static void ring_doorbell(uint32_t slot, uint32_t endpoint) {
    __asm__ volatile("fence w, w" : : : "memory");
    xhci.db[slot] = endpoint;
}

/* Takes the next event, or times out.
 *
 * **The cycle bit is what says an entry is the controller's work rather than
 * stale memory.** The ring is not emptied; the controller writes round it and
 * flips the meaning of the bit each lap, so a driver that looked for a
 * non-zero entry would re-read last lap's events for ever. */
static int next_event(struct trb *out) {
    uint64_t until = timer_ns() + EVENT_TIMEOUT_NS;
    while (timer_ns() < until) {
        volatile struct trb *e = &xhci.event_ring[xhci.event_index];
        uint32_t control = e->control;
        if (((control & TRB_CYCLE) != 0) != xhci.event_cycle) {
            continue; /* not yet written this lap */
        }
        out->parameter = e->parameter;
        out->status = e->status;
        out->control = control;
        xhci.event_index++;
        if (xhci.event_index == RING_ENTRIES) {
            xhci.event_index = 0;
            xhci.event_cycle = !xhci.event_cycle;
        }
        /* **The dequeue pointer, with the handler-busy bit set.** Telling
         * the controller where the driver has read to is what lets it reuse
         * the entries; leaving it stale makes the ring appear full and the
         * controller stops raising events entirely. */
        wr64(xhci.rt, RT_ERDP,
             (xhci.event_ring_phys + xhci.event_index * sizeof(struct trb)) | (1ull << 3));
        return KERR_OK;
    }
    return KERR_TIMEDOUT;
}

static bool event_waiting(void);

/* Whether a wait has something new to look at: an event on the ring, or one more kept for waits
 * than when it last looked (`ctx`: that count). Read without the kernel lock. */
static bool something_came(const void *ctx) {
    return event_waiting() || kept_for_waits.count != *(const uint32_t *)ctx;
}

/* Waits until there is something to look at or `until`: with the kernel lock let go once threads
 * run, spinning with it at boot. */
static void wait_for_something(uint64_t until) {
    uint32_t seen = kept_for_waits.count;
    uint64_t now = timer_ns();
    if (waits_unlocked && now < until) {
        (void)irqwait_poll(something_came, &seen, until - now);
    }
}

static bool isoch_took(const struct trb *e); /* below, with the isochronous endpoints */

/* **An event met by somebody it is not for goes where its owner looks**, and
 * is never dropped. A report's or a port's is the poll's (`kept_events`); a
 * command's completion is a waiter's (`kept_for_waits`). Until 2026-12-29 a
 * command's completion met by the keyboard thread, or by the sound and
 * camera threads sorting the ring, was thrown away: the command's sender
 * then waited its two seconds out ("command type 16 got no completion", on
 * the board, while a hub's stalled request was being recovered). */
static void keep_for_its_owner(const struct trb *e) {
    static const struct usbevents_wanted a_command = {.type = USBEVENTS_COMMAND};
    struct usbevent other = as_usbevent(e);
    if (usbevents_worth_keeping(&other)) {
        usbevents_keep(&kept_events, &other);
    } else if (usbevents_is(&other, &a_command)) {
        usbevents_keep(&kept_for_waits, &other);
    }
}

/* Waits for the event `wanted` names: among those the poll kept for waits, then on the ring. What
 * is met on the ring and is not it is kept for the poll when it is somebody's. */
static int await_event_until(const struct usbevents_wanted *wanted, struct trb *out, uint64_t until) {
    while (timer_ns() < until) {
        struct usbevent e;
        if (usbevents_take_wanted(&kept_for_waits, wanted, &e)) {
            *out = (struct trb){.parameter = e.parameter, .status = e.status, .control = e.control};
            return KERR_OK;
        }
        if (!event_waiting()) {
            wait_for_something(until);
            continue;
        }
        if (next_event(out) != KERR_OK) {
            continue;
        }
        e = as_usbevent(out);
        if (isoch_took(out)) {
            continue; /* a sound or picture packet's: counted, nobody's answer */
        }
        if (usbevents_is(&e, wanted)) {
            return KERR_OK;
        }
        keep_for_its_owner(out);
    }
    return KERR_TIMEDOUT;
}

static int await_event(const struct usbevents_wanted *wanted, struct trb *out) {
    return await_event_until(wanted, out, timer_ns() + EVENT_TIMEOUT_NS);
}

/* **What the controller says when a command gets no answer**: its status
 * (halted, host-system error), whether the command ring is running, and
 * where the rings are — numbers to reason from, where "timed out" is none. */
static void report_a_silent_command(uint32_t control) {
    kprintf("xhci: command type %u got no completion: usbsts %08x crcr %08x, "
            "ring %llx, events %llx, ac64 %u\n",
            TRB_TYPE(control), rd32(xhci.op, OP_USBSTS), rd32(xhci.op, OP_CRCR),
            (unsigned long long)xhci.command_ring_phys,
            (unsigned long long)xhci.event_ring_phys,
            rd32(xhci.cap, CAP_HCCPARAMS1) & 1u);
    kprintf("xhci: erstsz %u erstba %08x erdp %08x, reading index %u cycle %u; "
            "events[0..3] control %08x %08x %08x %08x\n",
            rd32(xhci.rt, RT_ERSTSZ), rd32(xhci.rt, RT_ERSTBA), rd32(xhci.rt, RT_ERDP),
            xhci.event_index, xhci.event_cycle ? 1u : 0u, xhci.event_ring[0].control,
            xhci.event_ring[1].control, xhci.event_ring[2].control, xhci.event_ring[3].control);
}

/* Puts one command on the ring and waits for its completion event. */
static int do_command(uint64_t parameter, uint32_t control, struct trb *event) {
    struct trb *slot_trb = &xhci.command_ring[xhci.command_index];
    int rc;
    slot_trb->parameter = parameter;
    slot_trb->status = 0;
    /* The cycle bit last, as with every descriptor a device reads: the
     * controller may act the moment it sees the bit, and the rest of the
     * entry has to be there already. */
    __asm__ volatile("fence w, w" : : : "memory");
    slot_trb->control = control | (xhci.command_cycle ? TRB_CYCLE : 0u);
    xhci.command_index++;
    if (xhci.command_index >= RING_ENTRIES - 1u) {
        /* **A link TRB back to the start, rather than wrapping the index.**
         * The controller follows the ring by reading entries, so the end of
         * the ring has to *say* where the ring continues. */
        struct trb *link = &xhci.command_ring[RING_ENTRIES - 1u];
        link->parameter = xhci.command_ring_phys; /* back to the start */
        link->status = 0;
        link->control = TRB_SET_TYPE(TRB_LINK) | (1u << 1) |
                        (xhci.command_cycle ? TRB_CYCLE : 0u);
        xhci.command_index = 0;
        xhci.command_cycle = !xhci.command_cycle;
    }
    ring_doorbell(0, 0);
    rc = await_event(&(struct usbevents_wanted){.type = USBEVENTS_COMMAND}, event);
    if (rc != KERR_OK) {
        report_a_silent_command(control);
        return rc;
    }
    if (COMPLETION_CODE(event->status) != COMPLETION_SUCCESS) {
        kprintf("xhci: a command failed, completion code %u\n", COMPLETION_CODE(event->status));
        return KERR_IO;
    }
    return KERR_OK;
}

/* ── enumerating devices ───────────────────────────────────────────────── */

/* Where a field lives in a context, given that contexts are 32 or 64 bytes.
 * Every access goes through this rather than through a struct, because a
 * struct would have to be one size or the other and the controller decides. */
static volatile uint32_t *context_word(void *context, uint32_t index, uint32_t word) {
    uint8_t *at = (uint8_t *)context + index * xhci.context_bytes;
    return (volatile uint32_t *)(at + word * 4u);
}

/* The largest a control transfer's first packet may be, which depends on the
 * speed the port reports. Getting it wrong is not a performance matter: the
 * controller splits transfers by this number, and a wrong one makes the
 * device's first descriptor read return a short or corrupt packet. */
static uint32_t max_packet_for(uint32_t speed) {
    switch (speed) {
    case 4: return 512u; /* SuperSpeed */
    case 3: return 64u;  /* High-speed */
    case 2: return 8u;   /* Low-speed */
    default: return 64u; /* Full-speed may be 8, 16, 32 or 64; 64 is asked for
                          * and the device's own descriptor corrects it */
    }
}

/* A transfer ring: endpoint 0's and each interrupt endpoint's. */
struct xring {
    struct trb *trbs;
    phys_t phys;
    uint32_t index;
    bool cycle;
};

static int xring_make(struct xring *r) {
    r->trbs = dma_page(&r->phys);
    r->index = 0;
    r->cycle = true;
    return r->trbs == NULL ? KERR_NOMEM : KERR_OK;
}

/* Where the next TRB goes, as the controller addresses it: a dequeue pointer
 * set there skips whatever was queued before. */
static phys_t xring_next(const struct xring *r) {
    return r->phys + r->index * sizeof(struct trb);
}

/* Puts one TRB on a ring, wrapping through a Link TRB at the end (the ring
 * would otherwise run off its page after ~85 control transfers). The cycle
 * bit goes last: the controller may act the moment it sees it. */
static void xring_put(struct xring *r, uint64_t parameter, uint32_t status, uint32_t control) {
    if (r->index == RING_ENTRIES - 1u) {
        r->trbs[r->index].parameter = r->phys;
        r->trbs[r->index].status = 0;
        r->trbs[r->index].control =
            TRB_SET_TYPE(TRB_LINK) | (1u << 1) | (r->cycle ? TRB_CYCLE : 0u);
        r->index = 0;
        r->cycle = !r->cycle;
    }
    r->trbs[r->index].parameter = parameter;
    r->trbs[r->index].status = status;
    __asm__ volatile("fence w, w" : : : "memory");
    r->trbs[r->index].control = control | (r->cycle ? TRB_CYCLE : 0u);
    r->index++;
}

/* A device on a root port, addressed: its slot, contexts, endpoint 0's ring
 * and a page for what its control transfers carry. */
struct enumerated {
    uint32_t slot;
    uint32_t speed;
    uint32_t context_entries; /* the slot context's: the highest endpoint index in use */
    void *input_context;
    phys_t input_context_phys;
    void *device_context; /* the output context: what the controller says of the slot */
    struct xring ep0;
    uint8_t *buffer;
    phys_t buffer_phys;
    struct xhci_device info;
    uint32_t root_port; /* the root hub's port it is reached through */
    uint32_t route;     /* the route string: 0 on a root port */
    uint32_t tier;      /* how many hubs are between it and the root port */
    uint32_t tt_slot;   /* the hub whose transaction translator reaches it; 0: none */
    uint32_t tt_port;
    uint32_t hub_ports; /* a hub's, once configured */
    uint32_t ep0_packet; /* endpoint 0's largest packet, as the controller was told */
    bool hub_ready;     /* a hub configured, told to the controller, its ports powered */
    bool gone;          /* pulled out: its entry is free for the next device that comes */
    uint32_t seen_ports;   /* a hub's ports with something new on them at the last look, not yet enumerated */
    uint32_t failed_ports; /* a hub's ports whose device would not enumerate: left alone until it goes */
    uint32_t resting_ports; /* a hub's ports with their power taken away, to be given back once the device is seen gone */
    uint32_t rested_ports;  /* a hub's ports rested already for the device on them: once for each plugging in */
};

static struct {
    struct enumerated dev[XHCI_DEVICES];
    uint32_t count;
    bool done;
} usb;

/* The slot context and endpoint 0's in the input context: the route string,
 * the speed, one context entry, the root port, and the hub whose transaction
 * translator reaches it (none on a root port); endpoint 0 a control endpoint
 * with three retries and its ring. */
static void write_address_contexts(struct enumerated *dev) {
    void *ic = dev->input_context;
    *context_word(ic, 0, 1) = 0x3u; /* add the slot and ep0 */
    *context_word(ic, 1, 0) = (dev->route & 0xfffffu) | (dev->speed << 20) | (1u << 27);
    *context_word(ic, 1, 1) = dev->root_port << 16;
    *context_word(ic, 1, 2) = dev->tt_slot | (dev->tt_port << 8);
    dev->ep0_packet = max_packet_for(dev->speed);
    *context_word(ic, 2, 1) = (3u << 1) | (4u << 3) | (dev->ep0_packet << 16);
    *context_word(ic, 2, 2) = (uint32_t)(dev->ep0.phys) | 1u;
    *context_word(ic, 2, 3) = (uint32_t)(dev->ep0.phys >> 32);
    *context_word(ic, 2, 4) = 8u; /* average TRB length */
    dev->context_entries = 1u;
}

/* Address Device for the slot as its input context stands: with `block`,
 * the slot goes to the Default state and no SET_ADDRESS is sent (the device
 * stays at address 0); without, the device is given its address. */
static int address_command(struct enumerated *dev, bool block) {
    struct trb event;
    *context_word(dev->input_context, 0, 0) = 0;
    *context_word(dev->input_context, 0, 1) = 0x3u; /* the slot and ep0 */
    __asm__ volatile("fence w, w" : : : "memory");
    return do_command(dev->input_context_phys,
                      TRB_SET_TYPE(TRB_ADDRESS_DEVICE) | TRB_SLOT(dev->slot) | (block ? TRB_BSR : 0u), &event);
}

/* Asks for a slot, builds its contexts and addresses the device, whose
 * place (root port, route, speed, translator) is already set; with `block`,
 * the slot only (address_command). */
static int address_the_device(struct enumerated *dev, bool block) {
    struct trb event;
    phys_t device_context_phys = 0;
    int rc = do_command(0, TRB_SET_TYPE(TRB_ENABLE_SLOT), &event);
    if (rc != KERR_OK) {
        return rc;
    }
    dev->slot = (event.control >> 24) & 0xffu;
    if (dev->slot == 0 || dev->slot > xhci.slots) {
        return KERR_IO;
    }
    dev->device_context = dma_page(&device_context_phys);
    dev->input_context = dma_page(&dev->input_context_phys);
    if (dev->device_context == NULL || dev->input_context == NULL || xring_make(&dev->ep0) != KERR_OK) {
        return KERR_NOMEM;
    }
    /* The controller finds a slot's context through this array, so it is
     * what makes the slot exist as far as the hardware is concerned. */
    xhci.dcbaa[dev->slot] = device_context_phys;
    write_address_contexts(dev);
    return address_command(dev, block);
}

/* **What the controller says of a slot whose control transfer got no
 * answer**: the slot's state and address and endpoint 0's state and dequeue
 * pointer, from its output context (index 0 the slot, 1 endpoint 0), and
 * where the driver placed it. Numbers to reason from where "timed out" is
 * none: an unaddressed slot, a halted endpoint and a pointer that never moved
 * are three different failures. */
static void report_a_silent_transfer(const struct enumerated *dev) {
    void *oc = dev->device_context;
    kprintf("xhci: slot %u got no transfer event: usbsts %08x, slot state %u address %u, ep0 state %u "
            "dequeue %08x, slot dw0 %08x dw1 %08x dw2 %08x, route %05x port %u tt %u/%u speed %u\n",
            dev->slot, rd32(xhci.op, OP_USBSTS), *context_word(oc, 0, 3) >> 27, *context_word(oc, 0, 3) & 0xffu,
            *context_word(oc, 1, 0) & 7u, *context_word(oc, 1, 2), *context_word(oc, 0, 0),
            *context_word(oc, 0, 1), *context_word(oc, 0, 2), dev->route, dev->root_port, dev->tt_slot,
            dev->tt_port, dev->speed);
}

/* **A full-speed device right behind the VL805's hub, on its old firmware:
 * the transfer does not start in microframe 0.** Its translator works out
 * the frame's end wrongly, so a transaction it starts there may still be on
 * the wire when the next start of frame goes out. The doorbell waits until
 * the microframe index has moved off 0, at most 200 us (more than the 125 us
 * a microframe lasts), then rings anyway. */
#define TT_TIMING_POLL_NS 10000ull
#define TT_TIMING_TRIES 20u

static void vl805_hub_tt_timing(const struct enumerated *dev) {
    if (!xhci.vl805_tt_timing || dev->speed != 1u || dev->tt_slot == 0u || (dev->route >> 4) != 0u) {
        return;
    }
    for (uint32_t i = 0; i < TT_TIMING_TRIES * 5u; i++) {
        uint32_t uframe = rd32(xhci.rt, RT_MFINDEX) & 7u;
        if (uframe >= 1u && uframe <= 4u) {
            break; /* early in the frame: the transaction ends well before the next start of frame */
        }
        uint64_t until = timer_ns() + TT_TIMING_POLL_NS;
        while (timer_ns() < until) {
        }
    }
}

/* A control transfer that got no answer, abandoned: endpoint 0 stopped (the
 * controller then writes where it was into the context, which the report
 * shows: the setup, data or status TRB), and its dequeue pointer moved past
 * what was queued, so a later request starts clean. */
static void abandon_ep0(struct enumerated *dev, uint64_t setup) {
    struct trb event;
    int rc = do_command(0, TRB_SET_TYPE(TRB_STOP_ENDPOINT) | TRB_SLOT(dev->slot) | TRB_ENDPOINT(1u), &event);
    kprintf("xhci: request %016llx to slot %u abandoned (stop rc %d); ring at %08x\n", (unsigned long long)setup,
            dev->slot, rc, (uint32_t)dev->ep0.phys);
    report_a_silent_transfer(dev);
    (void)do_command(xring_next(&dev->ep0) | (dev->ep0.cycle ? 1u : 0u),
                     TRB_SET_TYPE(TRB_SET_TR_DEQUEUE) | TRB_SLOT(dev->slot) | TRB_ENDPOINT(1u), &event);
}

/* Endpoint 0 halted on a STALL (a request the device does not do): reset it
 * and move its dequeue pointer past what was queued, or every later control
 * transfer to the device fails behind it. */
static void recover_ep0(struct enumerated *dev) {
    struct trb event;
    if (do_command(0, TRB_SET_TYPE(TRB_RESET_ENDPOINT) | TRB_SLOT(dev->slot) | TRB_ENDPOINT(1u),
                   &event) != KERR_OK) {
        return;
    }
    (void)do_command(xring_next(&dev->ep0) | (dev->ep0.cycle ? 1u : 0u),
                     TRB_SET_TYPE(TRB_SET_TR_DEQUEUE) | TRB_SLOT(dev->slot) | TRB_ENDPOINT(1u),
                     &event);
}

/* Whether a transfer that ended so leaves its endpoint halted (xHCI 4.8.3): a stall, a babble, a
 * transaction error. Each wants Reset Endpoint before the endpoint answers again. Only the stall
 * was recovered until a webcam babbled at its first request after power-on (a Logitech C922, one
 * boot in two) and every request after it timed out, two seconds each. */
static bool halts_the_endpoint(uint32_t code) {
    return code == COMPLETION_STALL || code == COMPLETION_BABBLE || code == COMPLETION_TRANSACTION;
}

/* One control transfer: setup, an optional data stage, and the status
 * stage — the protocol, not an optimisation: a transfer missing its status
 * stage leaves the endpoint halted for everything after it. The data stage's
 * direction is the request type's top bit; the status stage goes the other
 * way, or in when there is no data. */
static int control(struct enumerated *dev, const struct xhci_setup *r, phys_t buffer_phys) {
    struct trb event;
    bool in = (r->type & 0x80u) != 0;
    uint32_t trt = r->length == 0 ? 0u : (in ? 3u : 2u);
    uint64_t setup = (uint64_t)r->type | ((uint64_t)r->request << 8) |
                     ((uint64_t)r->value << 16) | ((uint64_t)r->index << 32) |
                     ((uint64_t)r->length << 48);
    xring_put(&dev->ep0, setup, 8u, TRB_SET_TYPE(TRB_SETUP) | TRB_IDT | (trt << 16));
    if (r->length != 0) {
        xring_put(&dev->ep0, buffer_phys, r->length, TRB_SET_TYPE(TRB_DATA) | (in ? (1u << 16) : 0u));
    }
    xring_put(&dev->ep0, 0, 0, TRB_SET_TYPE(TRB_STATUS) | TRB_IOC | (in && r->length != 0 ? 0u : (1u << 16)));
    vl805_hub_tt_timing(dev);
    /* Endpoint 0's doorbell is 1: 0 belongs to the command ring. */
    ring_doorbell(dev->slot, 1u);
    if (await_event(&(struct usbevents_wanted){USBEVENTS_TRANSFER, dev->slot, 1u}, &event) != KERR_OK) { /* endpoint 0 is context 1 */
        abandon_ep0(dev, setup);
        return KERR_TIMEDOUT;
    }
    if (COMPLETION_CODE(event.status) != COMPLETION_SUCCESS) {
        kprintf("xhci: control request %02x/%02x failed, completion code %u\n", r->type,
                r->request, COMPLETION_CODE(event.status));
        if (halts_the_endpoint(COMPLETION_CODE(event.status))) {
            recover_ep0(dev);
        }
        return KERR_IO;
    }
    return KERR_OK;
}

/* Endpoint 0's largest packet, told to the controller (Evaluate Context): a
 * full-speed device's may be 8, 16 or 32 rather than the 64 assumed. */
static int set_ep0_max_packet(struct enumerated *dev, uint32_t packet) {
    struct trb event;
    void *ic = dev->input_context;
    *context_word(ic, 0, 0) = 0;
    *context_word(ic, 0, 1) = 1u << 1; /* endpoint 0's context only */
    *context_word(ic, 2, 1) = (*context_word(ic, 2, 1) & 0xffffu) | (packet << 16);
    __asm__ volatile("fence w, w" : : : "memory");
    return do_command(dev->input_context_phys,
                      TRB_SET_TYPE(TRB_EVALUATE_CONTEXT) | TRB_SLOT(dev->slot), &event);
}

/* The device descriptor, into the device's page. At full speed a first read
 * learns the real packet size from byte 7: asked with a length of 64, as
 * Linux asks, the device answers its first packet (8 bytes or more) and the
 * short packet ends the stage. */
static int read_device_descriptor(struct enumerated *dev) {
    static const struct xhci_setup first64 = {0x80u, 6u, 0x0100u, 0, 64u};
    static const struct xhci_setup whole = {0x80u, 6u, 0x0100u, 0, 18u};
    if (dev->speed == 1u) {
        int rc = control(dev, &first64, dev->buffer_phys);
        uint8_t packet = dev->buffer[7];
        if (rc == KERR_OK && packet != dev->ep0_packet &&
            (packet == 8u || packet == 16u || packet == 32u || packet == 64u)) {
            rc = set_ep0_max_packet(dev, packet);
            dev->ep0_packet = packet;
        }
        if (rc != KERR_OK) {
            return rc;
        }
    }
    return control(dev, &whole, dev->buffer_phys);
}

static void remember_the_descriptor(struct enumerated *dev) {
    const uint8_t *d = dev->buffer;
    dev->info.port = dev->root_port;
    dev->info.route = dev->route;
    dev->info.slot = dev->slot;
    dev->info.speed = dev->speed;
    dev->info.vendor = (uint16_t)(d[8] | (d[9] << 8));
    dev->info.product = (uint16_t)(d[10] | (d[11] << 8));
    dev->info.device_class = d[4];
    dev->info.max_packet0 = d[7];
}

/* Addresses a device whose place is set and reads its device descriptor. */
/* The address given after the descriptor was read at address 0: endpoint 0
 * goes on from where its ring is (its context still names the ring's start),
 * and the address settles before it is used — USB 2.0 gives a device 2 ms
 * (SET_ADDRESS recovery), Linux waits 10. */
static int give_the_address(struct enumerated *dev) {
    phys_t next = xring_next(&dev->ep0);
    int rc;
    *context_word(dev->input_context, 2, 2) = (uint32_t)next | (dev->ep0.cycle ? 1u : 0u);
    *context_word(dev->input_context, 2, 3) = (uint32_t)(next >> 32);
    rc = address_command(dev, false);
    if (rc == KERR_OK) {
        uint64_t until = timer_ns() + ADDRESS_SETTLE_NS;
        while (timer_ns() < until) {
        }
    }
    return rc;
}

/* **Behind a hub, the descriptor first, at the default address** (Linux's
 * order): the board's wireless receiver, behind the VL805 hub's translator,
 * took SET_ADDRESS and then never answered a descriptor read at its new
 * address (stopped in the data stage); on a root port the address comes
 * first, the order that has always worked there. */
static int enumerate_device(struct enumerated *dev) {
    bool descriptor_first = dev->route != 0u;
    int rc;
    dev->buffer = dma_page(&dev->buffer_phys);
    if (dev->buffer == NULL) {
        return KERR_NOMEM;
    }
    rc = address_the_device(dev, descriptor_first);
    rc = rc != KERR_OK ? rc : read_device_descriptor(dev);
    if (rc == KERR_OK && descriptor_first) {
        rc = give_the_address(dev);
    }
    if (rc == KERR_OK) {
        remember_the_descriptor(dev);
    }
    return rc;
}

/* What is on root port n. KERR_NOENT when nothing is there or the port did
 * not enable. */
static int enumerate_port(uint32_t n, struct enumerated *dev) {
    uint32_t sc = rd32(xhci.op, OP_PORTSC(n));
    if ((sc & PORTSC_CCS) == 0 || (sc & PORTSC_PED) == 0) {
        return KERR_NOENT; /* nothing attached, or it did not enable */
    }
    *dev = (struct enumerated){.root_port = n, .speed = (sc >> 10) & 0xfu};
    return enumerate_device(dev);
}

/* ── devices behind a hub on a root port ───────────────────────────────── */

#define USB_CLASS_HUB 0x09u
#define USB_CLEAR_FEATURE 1u
#define USB_SET_FEATURE 3u
#define HUB_RESET_TIMEOUT_NS 500000000ull /* a port reset is 10-20 ms; this bounds a hub that never says */
#define HUB_STATUS_POLL_NS 10000000ull
#define HUB_RESET_RECOVERY_NS 50000000ull /* TRSTRCY is 10 ms; a webcam (Logitech C922) babbled at its first requests one boot in two until given 50 */
#define HUB_DEBOUNCE_MS 100u              /* a connection settles before it is believed */

static void spin_ns(uint64_t ns) {
    uint64_t until = timer_ns() + ns;
    while (timer_ns() < until) {
    }
}

static int hub_port_feature(struct enumerated *hub, uint8_t request, uint16_t feature, uint32_t port) {
    const struct xhci_setup s = {0x23u, request, feature, (uint16_t)port, 0};
    return control(hub, &s, 0);
}

#define SPEED_SUPER 4u /* the port speed ID of SuperSpeed; above it, faster still */

/* wPortStatus and wPortChange of one of the hub's ports. */
static int hub_port_status(struct enumerated *hub, uint32_t port, uint32_t *status, uint32_t *change) {
    const struct xhci_setup get = {0xa3u, 0u, 0, (uint16_t)port, 4u};
    int rc = control(hub, &get, hub->buffer_phys);
    *status = rc == KERR_OK ? (uint32_t)(hub->buffer[0] | (hub->buffer[1] << 8)) : 0u;
    *change = rc == KERR_OK ? (uint32_t)(hub->buffer[2] | (hub->buffer[3] << 8)) : 0u;
    return rc;
}

/* Picks the first configuration: what a hub needs before its class requests
 * mean anything. */
static int configure_first(struct enumerated *hub) {
    static const struct xhci_setup config_descriptor = {0x80u, 6u, 0x0200u, 0, 9u};
    struct xhci_setup set = {0x00u, 9u, 0, 0, 0};
    int rc = control(hub, &config_descriptor, hub->buffer_phys);
    if (rc != KERR_OK) {
        return rc;
    }
    set.value = hub->buffer[5]; /* bConfigurationValue */
    return control(hub, &set, 0);
}

/* The slot is a hub's (Configure Endpoint, the slot context alone): its port
 * count, and at high speed its translator's think time, which the controller
 * needs to schedule split transactions to what is behind it. */
static int tell_the_controller_it_is_a_hub(struct enumerated *hub, const struct usbhub_descriptor *d) {
    struct trb event;
    void *ic = hub->input_context;
    *context_word(ic, 0, 0) = 0;
    *context_word(ic, 0, 1) = 1u; /* the slot context only */
    *context_word(ic, 1, 0) |= 1u << 26;
    *context_word(ic, 1, 1) = (*context_word(ic, 1, 1) & 0x00ffffffu) | ((uint32_t)d->ports << 24);
    if (hub->speed == 3u) {
        *context_word(ic, 1, 2) = (*context_word(ic, 1, 2) & ~(3u << 16)) | ((uint32_t)d->think_time << 16);
    }
    __asm__ volatile("fence w, w" : : : "memory");
    return do_command(hub->input_context_phys,
                      TRB_SET_TYPE(TRB_CONFIGURE_ENDPOINT) | TRB_SLOT(hub->slot), &event);
}

/* Powers every port, then waits the hub's own power-on time and the debounce. */
static int power_the_ports(struct enumerated *hub, uint32_t ports, uint32_t power_good_ms) {
    for (uint32_t p = 1; p <= ports; p++) {
        int rc = hub_port_feature(hub, USB_SET_FEATURE, USBHUB_FEATURE_PORT_POWER, p);
        if (rc != KERR_OK) {
            return rc;
        }
    }
    spin_ns(((uint64_t)power_good_ms + HUB_DEBOUNCE_MS) * 1000000u);
    return KERR_OK;
}

/* A hub on a root port, made ready: configured, its descriptor read, told to
 * the controller, its ports powered. */
static int configure_the_hub(struct enumerated *hub, struct usbhub_descriptor *d) {
    bool super = hub->speed >= SPEED_SUPER;
    const struct xhci_setup hub_descriptor = {0xa0u, 6u, (uint16_t)((super ? USBHUB_DESCRIPTOR_SUPER : USBHUB_DESCRIPTOR) << 8),
                                              0, super ? 12u : 32u};
    const struct xhci_setup depth = {0x20u, USBHUB_REQUEST_SET_DEPTH, (uint16_t)hub->tier, 0, 0};
    int rc = configure_first(hub);
    rc = rc != KERR_OK ? rc : control(hub, &hub_descriptor, hub->buffer_phys);
    if (rc != KERR_OK || !usbhub_parse(hub->buffer, hub_descriptor.length, d)) {
        return rc != KERR_OK ? rc : KERR_IO;
    }
    if (super && control(hub, &depth, 0) != KERR_OK) {
        kprintf("xhci: the SuperSpeed hub in slot %u did not take its depth; going on\n", hub->slot);
    }
    if (tell_the_controller_it_is_a_hub(hub, d) != KERR_OK) {
        kprintf("xhci: the controller was not told slot %u is a hub; going on\n", hub->slot);
    }
    rc = power_the_ports(hub, d->ports, d->power_on_ms);
    hub->hub_ports = d->ports;
    hub->hub_ready = rc == KERR_OK;
    return rc;
}

/* Whether `status` is a SuperSpeed hub's port that is enabled with its link running (U0). */
static bool super_port_runs(const struct enumerated *hub, uint32_t status) {
    return hub->speed >= SPEED_SUPER && (status & USBHUB_STATUS_ENABLE) != 0u &&
           (status & USBHUB_SUPER_LINK_MASK) == 0u;
}

/* Resets a connected port and waits for its reset to end; `status` is the
 * port's status before it, and after it (enabled, and the speed). */
static int reset_hub_port(struct enumerated *hub, uint32_t port, uint32_t *status) {
    uint32_t change = 0;
    uint64_t until = timer_ns() + HUB_RESET_TIMEOUT_NS;
    int rc;
    if (super_port_runs(hub, *status)) {
        return KERR_OK; /* a SuperSpeed port trains and enables by itself, as a root port does */
    }
    rc = hub_port_feature(hub, USB_SET_FEATURE, USBHUB_FEATURE_PORT_RESET, port);
    while (rc == KERR_OK && (change & USBHUB_CHANGE_RESET) == 0u && timer_ns() < until) {
        spin_ns(HUB_STATUS_POLL_NS);
        rc = hub_port_status(hub, port, status, &change);
    }
    if (rc != KERR_OK || (change & USBHUB_CHANGE_RESET) == 0u) {
        return rc != KERR_OK ? rc : KERR_TIMEDOUT;
    }
    (void)hub_port_feature(hub, USB_CLEAR_FEATURE, USBHUB_FEATURE_C_PORT_RESET, port);
    (void)hub_port_feature(hub, USB_CLEAR_FEATURE, USBHUB_FEATURE_C_PORT_CONNECTION, port);
    if (hub->speed >= SPEED_SUPER) {
        (void)hub_port_feature(hub, USB_CLEAR_FEATURE, USBHUB_FEATURE_C_BH_PORT_RESET, port);
        (void)hub_port_feature(hub, USB_CLEAR_FEATURE, USBHUB_FEATURE_C_PORT_LINK_STATE, port);
    }
    spin_ns(HUB_RESET_RECOVERY_NS);
    return KERR_OK;
}

/* The place of what answered on the hub's port: its route, speed, and the
 * hub's translator when it is slower than a high-speed hub. */
static void place_behind(const struct enumerated *hub, uint32_t port, uint32_t status, struct enumerated *dev) {
    /* Behind a SuperSpeed hub everything is SuperSpeed: its status word's bits 9 and 10 are not speeds. */
    *dev = (struct enumerated){.root_port = hub->root_port, .tier = hub->tier + 1u,
                               .speed = hub->speed >= SPEED_SUPER ? hub->speed : usbhub_speed(status)};
    (void)usbhub_route(hub->route, hub->tier, port, &dev->route);
    if (usbhub_needs_tt(hub->speed, dev->speed)) {
        dev->tt_slot = hub->slot;
        dev->tt_port = port;
    } else if (dev->speed != 3u && hub->tt_slot != 0u) {
        dev->tt_slot = hub->tt_slot; /* behind a full-speed hub: the translator that reaches that hub */
        dev->tt_port = hub->tt_port;
    }
}

/* Whether an entry holds a device that is there now. */
static bool is_there(const struct enumerated *dev) {
    return dev->slot != 0u && !dev->gone;
}

/* An entry for a device about to be enumerated: one a device left, or the
 * next never used. NULL when every one holds a device. */
static struct enumerated *spare_entry(void) {
    for (uint32_t i = 0; i < usb.count; i++) {
        if (!is_there(&usb.dev[i])) {
            return &usb.dev[i];
        }
    }
    return usb.count < XHCI_DEVICES ? &usb.dev[usb.count] : NULL;
}

/* The spare entry now holds a device. */
static void entry_taken(const struct enumerated *dev) {
    if (dev == &usb.dev[usb.count]) {
        usb.count++;
    }
}

/* What is on a hub's port, enumerated into a spare entry: the entry, or
 * NULL when nothing is there, it would not enumerate, or no entry is left. */
static struct enumerated *enumerate_hub_port(struct enumerated *hub, uint32_t port) {
    struct enumerated *dev = spare_entry();
    uint32_t status = 0, change = 0;
    int rc = dev != NULL ? hub_port_status(hub, port, &status, &change) : KERR_NOMEM;
    if (rc != KERR_OK || (status & USBHUB_STATUS_CONNECTION) == 0u) {
        return NULL;
    }
    rc = reset_hub_port(hub, port, &status);
    if (rc != KERR_OK || (status & USBHUB_STATUS_ENABLE) == 0u) {
        kprintf("xhci: hub port %u did not enable (rc %d, status %04x)\n", port, rc, status);
        return NULL;
    }
    place_behind(hub, port, status, dev);
    rc = enumerate_device(dev);
    if (rc != KERR_OK) {
        kprintf("xhci: hub port %u would not enumerate (rc %d)\n", port, rc);
        *dev = (struct enumerated){0};
        return NULL;
    }
    kprintf("xhci: hub on port %u, its port %u: %04x:%04x, speed %u, route %05x%s\n", hub->root_port,
            port, dev->info.vendor, dev->info.product, dev->speed, dev->route,
            dev->tt_slot != 0u ? ", through the hub's transaction translator" : "");
    entry_taken(dev);
    return dev;
}

/* Every hub, and what is on its ports: a hub found behind a hub is looked
 * into in its turn (the list grows as the walk goes), as deep as a route
 * string can say (five hubs). */
static void enumerate_behind_hubs(void) {
    for (uint32_t i = 0; i < usb.count; i++) {
        struct enumerated *hub = &usb.dev[i];
        struct usbhub_descriptor d;
        if (hub->info.device_class != USB_CLASS_HUB || hub->tier >= USBHUB_TIERS_MAX) {
            continue;
        }
        if (configure_the_hub(hub, &d) != KERR_OK) {
            kprintf("xhci: the hub on port %u would not be configured\n", hub->root_port);
            continue;
        }
        /* The controller's view of the hub: bit 26 of dw0 says hub, dw1's top
         * byte its ports, dw2 bits 16-17 the TT think time. */
        kprintf("xhci: hub slot %u: %u ports, think time %u; slot dw0 %08x dw1 %08x dw2 %08x\n", hub->slot,
                d.ports, d.think_time, *context_word(hub->device_context, 0, 0),
                *context_word(hub->device_context, 0, 1), *context_word(hub->device_context, 0, 2));
        for (uint32_t p = 1; p <= d.ports && usb.count < XHCI_DEVICES; p++) {
            (void)enumerate_hub_port(hub, p);
        }
    }
}

uint32_t xhci_enumerate_all(void) {
    if (!xhci.running || usb.done) {
        return usb.count;
    }
    usb.done = true;
    for (uint32_t n = 1; n <= xhci.ports && usb.count < XHCI_DEVICES; n++) {
        struct enumerated *dev = &usb.dev[usb.count];
        int rc = enumerate_port(n, dev);
        if (rc == KERR_OK) {
            usb.count++;
        } else if (rc != KERR_NOENT) {
            /* Its slot and pages stay taken: a boot-time loss, bounded by the
             * port count. */
            kprintf("xhci: port %u would not enumerate (rc %d)\n", n, rc);
            *dev = (struct enumerated){0};
        }
    }
    enumerate_behind_hubs();
    restarting = false;
    return usb.count;
}

int xhci_device_info(uint32_t device, struct xhci_device *out) {
    if (device >= usb.count || !is_there(&usb.dev[device])) {
        return KERR_NOENT;
    }
    *out = usb.dev[device].info;
    return KERR_OK;
}

int xhci_enumerate_first_port(struct xhci_device *out) {
    if (!xhci.running) {
        return KERR_NODEV;
    }
    (void)xhci_enumerate_all();
    return xhci_device_info(0, out);
}

/* ── interrupt IN endpoints ────────────────────────────────────────────── */

/* Transfers kept in flight on each endpoint, and the room for each one's
 * data: a report comes while the driver handles the last, and a boot
 * keyboard's or mouse's packet is 8 bytes or less. */
#define PIPE_TRANSFERS 4u
#define PIPE_BUFFER 256u
#define PIPE_WIDE (XHCI_BULK_MAX / PIPE_TRANSFERS) /* a wide pipe's transfer: 16 KiB, four to a run */
#define POLL_EVENTS_MAX 64u /* events taken by one poll: bounds the time under the lock */

struct pipe {
    struct enumerated *dev;
    struct xring ring;
    uint8_t *data;
    phys_t data_phys;
    uint32_t dci;
    uint32_t length;  /* what each transfer asks for */
    uint32_t stride;  /* each transfer's room in `data`: PIPE_BUFFER in a page, PIPE_WIDE in a run */
    uint32_t packet;  /* the endpoint's largest packet */
    uint32_t type;    /* the endpoint context's type: interrupt IN, or bulk IN for one that is listened to the same way */
    bool halted;
    bool gone; /* its device was pulled out */
};

static struct {
    struct pipe p[XHCI_PIPES];
    uint32_t count;
    bool polling;
    uint64_t halts;
} pipes;

int xhci_control(uint32_t device, const struct xhci_setup *setup, void *data) {
    struct enumerated *dev;
    int rc;
    if (device >= usb.count || !is_there(&usb.dev[device])) {
        return KERR_NOENT;
    }
    if (setup->length > 4096u) {
        return KERR_INVAL;
    }
    dev = &usb.dev[device];
    bus_take();
    if ((setup->type & 0x80u) == 0 && setup->length != 0) {
        for (uint32_t i = 0; i < setup->length; i++) {
            dev->buffer[i] = ((const uint8_t *)data)[i];
        }
    }
    rc = control(dev, setup, dev->buffer_phys);
    if (rc == KERR_OK && (setup->type & 0x80u) != 0) {
        for (uint32_t i = 0; i < setup->length; i++) {
            ((uint8_t *)data)[i] = dev->buffer[i];
        }
    }
    bus_give();
    return rc;
}

#define EP_TYPE_INTERRUPT_IN 7u
#define EP_TYPE_BULK_IN 6u

/* The endpoint's context: an IN endpoint of the pipe's type with three
 * retries, its packet, its period (0 for a bulk one), its ring, and the
 * payload per period. */
static void write_interrupt_context(struct enumerated *dev, const struct pipe *p, uint8_t interval) {
    void *ic = dev->input_context;
    uint32_t at = p->dci + 1u; /* index 0 is the control block, 1 the slot */
    for (uint32_t w = 0; w < xhci.context_bytes / 4u; w++) {
        *context_word(ic, at, w) = 0;
    }
    *context_word(ic, at, 0) = (uint32_t)interval << 16;
    *context_word(ic, at, 1) = (3u << 1) | (p->type << 3) | (p->packet << 16);
    *context_word(ic, at, 2) = (uint32_t)p->ring.phys | 1u;
    *context_word(ic, at, 3) = (uint32_t)(p->ring.phys >> 32);
    *context_word(ic, at, 4) = p->length | (p->packet << 16);
}

/* Configure Endpoint: adds the endpoint, and raises the slot's context
 * entries to cover it (a controller reads no endpoint past that count). */
static int configure_interrupt_endpoint(struct enumerated *dev, const struct pipe *p, uint8_t interval) {
    struct trb event;
    void *ic = dev->input_context;
    dev->context_entries = p->dci > dev->context_entries ? p->dci : dev->context_entries;
    *context_word(ic, 0, 0) = 0;
    *context_word(ic, 0, 1) = 1u | (1u << p->dci);
    *context_word(ic, 1, 0) = (*context_word(ic, 1, 0) & ~(0x1fu << 27)) | (dev->context_entries << 27);
    write_interrupt_context(dev, p, interval);
    __asm__ volatile("fence w, w" : : : "memory");
    return do_command(dev->input_context_phys,
                      TRB_SET_TYPE(TRB_CONFIGURE_ENDPOINT) | TRB_SLOT(dev->slot), &event);
}

static void pipe_queue(struct pipe *p, phys_t buffer); /* below, with the poll */

/* An interrupt pipe's entry: one a device left (its page and ring kept), or
 * the next never used. NULL when every one is in use. */
static struct pipe *spare_pipe_of(uint32_t stride) {
    for (uint32_t i = 0; i < pipes.count; i++) {
        if (pipes.p[i].gone && pipes.p[i].stride == stride) { /* its memory is of the size wanted */
            return &pipes.p[i];
        }
    }
    return pipes.count < XHCI_PIPES ? &pipes.p[pipes.count] : NULL;
}

static struct pipe *spare_pipe(void) {
    return spare_pipe_of(PIPE_BUFFER);
}

static int interrupt_args_ok(uint32_t device, uint8_t endpoint, uint16_t max_packet) {
    if (device >= usb.count) {
        return KERR_NOENT;
    }
    if (spare_pipe() == NULL) {
        return KERR_NOMEM;
    }
    if ((endpoint & 0x80u) == 0 || usbdesc_dci(endpoint) == 0 || max_packet == 0 ||
        max_packet > PIPE_BUFFER) {
        return KERR_INVAL;
    }
    return KERR_OK;
}

/* The pipe's page and ring: the ones its entry had from a device that left,
 * emptied, or new ones. */
static int ready_the_pipes_memory(struct pipe *p) {
    if (p->data == NULL) {
        p->data = p->stride == PIPE_BUFFER ? dma_page(&p->data_phys) : xhci_dma_run(&p->data_phys);
    }
    if (p->data == NULL) {
        return KERR_NOMEM;
    }
    if (p->ring.trbs == NULL) {
        return xring_make(&p->ring);
    }
    for (uint32_t i = 0; i < RING_ENTRIES; i++) {
        p->ring.trbs[i] = (struct trb){0};
    }
    p->ring.index = 0;
    p->ring.cycle = true;
    return KERR_OK;
}

/* What a listened-to pipe is opened as. */
struct pipe_shape {
    uint8_t endpoint;
    uint32_t type, packet, length; /* a length over PIPE_BUFFER is a wide pipe's: PIPE_WIDE */
    uint8_t interval; /* the context's, already in the controller's units */
};

/* A pipe that is listened to, made and its endpoint configured: its handle,
 * or an error. The arguments are the caller's to have checked. */
static int open_a_listened_pipe(uint32_t device, const struct pipe_shape *shape) {
    uint32_t stride = shape->length > PIPE_BUFFER ? PIPE_WIDE : PIPE_BUFFER;
    struct pipe *p = spare_pipe_of(stride), kept;
    int rc;
    if (p == NULL) {
        return KERR_NOMEM;
    }
    kept = p->gone ? *p : (struct pipe){0};
    *p = (struct pipe){.dev = &usb.dev[device], .dci = usbdesc_dci(shape->endpoint), .length = shape->length,
                       .stride = stride, .packet = shape->packet, .type = shape->type, .data = kept.data, .data_phys = kept.data_phys,
                       .ring = kept.ring, .gone = kept.gone};
    rc = ready_the_pipes_memory(p);
    if (rc == KERR_OK) {
        bus_take();
        rc = configure_interrupt_endpoint(p->dev, p, shape->interval);
        bus_give();
    }
    if (rc != KERR_OK) {
        return rc; /* a reused entry stays gone: free again */
    }
    p->gone = false;
    pipes.count += p == &pipes.p[pipes.count] ? 1u : 0u;
    return (int)(p - pipes.p);
}

int xhci_interrupt_open(uint32_t device, uint8_t endpoint, uint16_t max_packet, uint8_t b_interval) {
    int rc = interrupt_args_ok(device, endpoint, max_packet);
    if (rc != KERR_OK) {
        return rc;
    }
    return open_a_listened_pipe(device, &(struct pipe_shape){endpoint, EP_TYPE_INTERRUPT_IN, max_packet, max_packet,
                                                             usbdesc_xhci_interval(usb.dev[device].speed, b_interval)});
}

int xhci_bulk_listen_open(uint32_t device, uint8_t endpoint, uint16_t max_packet) {
    int rc = interrupt_args_ok(device, endpoint, max_packet);
    if (rc != KERR_OK) {
        return rc;
    }
    if (PIPE_BUFFER % max_packet != 0u) {
        return KERR_INVAL; /* a transfer must end on a packet's edge, or what follows it is lost */
    }
    return open_a_listened_pipe(device, &(struct pipe_shape){endpoint, EP_TYPE_BULK_IN, max_packet, PIPE_BUFFER, 0});
}

int xhci_bulk_listen_open_wide(uint32_t device, uint8_t endpoint, uint16_t max_packet) {
    if (device >= usb.count) {
        return KERR_NOENT;
    }
    if ((endpoint & 0x80u) == 0 || usbdesc_dci(endpoint) == 0 || max_packet == 0 || PIPE_WIDE % max_packet != 0u) {
        return KERR_INVAL;
    }
    return open_a_listened_pipe(device, &(struct pipe_shape){endpoint, EP_TYPE_BULK_IN, max_packet, PIPE_WIDE, 0});
}

uint32_t xhci_listen_asks(int pipe) {
    return pipe >= 0 && (uint32_t)pipe < pipes.count ? pipes.p[pipe].length : 0u;
}

void xhci_interrupt_start(int pipe) {
    struct pipe *p = pipe >= 0 && (uint32_t)pipe < pipes.count ? &pipes.p[pipe] : NULL;
    if (p == NULL || p->gone || !pipes.polling) {
        return; /* before the poll starts: xhci_poll_start queues every pipe's transfers */
    }
    bus_take();
    for (uint32_t t = 0; t < PIPE_TRANSFERS; t++) {
        pipe_queue(p, p->data_phys + t * p->stride);
    }
    ring_doorbell(p->dev->slot, p->dci);
    bus_give();
}

/* ── bulk endpoints (plan K10.1): a transfer at a time, waited for ────── */

#define BULK_PIPES 8u
#define EP_TYPE_BULK_OUT 2u
#define EP_TYPE_BULK_IN 6u
#define TRB_ISP (1u << 2) /* an event for a short packet too */

struct bulk_pipe {
    struct enumerated *dev;
    struct xring ring;
    uint32_t dci;
    bool in;
    bool gone; /* its device was pulled out: the entry and its ring are free for the next */
};

static struct {
    struct bulk_pipe p[BULK_PIPES];
    uint32_t count;
} bulks;

/* The endpoint's context: bulk, three tries, its largest packet and (SuperSpeed) its burst. */
static void write_bulk_context(struct enumerated *dev, const struct bulk_pipe *p, uint16_t max_packet, uint8_t burst) {
    void *ic = dev->input_context;
    uint32_t at = p->dci + 1u;
    for (uint32_t w = 0; w < xhci.context_bytes / 4u; w++) {
        *context_word(ic, at, w) = 0;
    }
    *context_word(ic, at, 1) = (3u << 1) | ((p->in ? EP_TYPE_BULK_IN : EP_TYPE_BULK_OUT) << 3) | ((uint32_t)burst << 8) |
                               ((uint32_t)max_packet << 16);
    *context_word(ic, at, 2) = (uint32_t)p->ring.phys | 1u;
    *context_word(ic, at, 3) = (uint32_t)(p->ring.phys >> 32);
    *context_word(ic, at, 4) = 3072u; /* the average transfer: a guess the controller schedules by */
}

static int configure_bulk_endpoint(struct enumerated *dev, const struct bulk_pipe *p, uint16_t max_packet, uint8_t burst) {
    struct trb event;
    void *ic = dev->input_context;
    dev->context_entries = p->dci > dev->context_entries ? p->dci : dev->context_entries;
    *context_word(ic, 0, 0) = 0;
    *context_word(ic, 0, 1) = 1u | (1u << p->dci);
    *context_word(ic, 1, 0) = (*context_word(ic, 1, 0) & ~(0x1fu << 27)) | (dev->context_entries << 27);
    write_bulk_context(dev, p, max_packet, burst);
    __asm__ volatile("fence w, w" : : : "memory");
    return do_command(dev->input_context_phys, TRB_SET_TYPE(TRB_CONFIGURE_ENDPOINT) | TRB_SLOT(dev->slot), &event);
}

void *xhci_dma_page(phys_t *phys) {
    return dma_page(phys);
}

void *xhci_dma_run(phys_t *phys) {
    uint64_t *words;
    if (mem_alloc_pages(XHCI_BULK_MAX / 4096u, XHCI_BULK_MAX / 4096u, phys) != KERR_OK) {
        return NULL;
    }
    words = mmu_phys_to_virt(*phys);
    for (uint32_t i = 0; i < XHCI_BULK_MAX / 8u; i++) {
        words[i] = 0;
    }
    return words;
}

/* A bulk pipe's entry: one a device left, its ring's page kept, or the
 * next never used. NULL when every one is in use. */
static struct bulk_pipe *spare_bulk(void) {
    for (uint32_t i = 0; i < bulks.count; i++) {
        if (bulks.p[i].gone) {
            return &bulks.p[i];
        }
    }
    return bulks.count < BULK_PIPES ? &bulks.p[bulks.count] : NULL;
}

/* The pipe's ring empty and from its start: a new one, or the page the
 * entry had, zeroed. */
static int fresh_ring(struct xring *r) {
    if (r->trbs == NULL) {
        return xring_make(r);
    }
    for (uint32_t i = 0; i < RING_ENTRIES; i++) {
        r->trbs[i] = (struct trb){0};
    }
    r->index = 0;
    r->cycle = true;
    return KERR_OK;
}

int xhci_bulk_open(uint32_t device, uint8_t endpoint, uint16_t max_packet, uint8_t burst) {
    struct bulk_pipe *p = spare_bulk();
    struct xring ring;
    int rc;
    if (device >= usb.count || !is_there(&usb.dev[device]) || p == NULL) {
        return p == NULL ? KERR_NOMEM : KERR_NOENT;
    }
    if (usbdesc_dci(endpoint) == 0 || max_packet == 0 || max_packet > 1024u || burst > 15u) {
        return KERR_INVAL;
    }
    ring = p->gone ? p->ring : (struct xring){0};
    *p = (struct bulk_pipe){.dev = &usb.dev[device], .dci = usbdesc_dci(endpoint), .in = (endpoint & 0x80u) != 0,
                            .ring = ring};
    if (fresh_ring(&p->ring) != KERR_OK) {
        return KERR_NOMEM;
    }
    bus_take();
    rc = configure_bulk_endpoint(p->dev, p, max_packet, burst);
    bus_give();
    if (rc != KERR_OK) {
        p->gone = p < &bulks.p[bulks.count]; /* a reused entry is free again */
        return rc;
    }
    bulks.count += p == &bulks.p[bulks.count] ? 1u : 0u;
    return (int)(p - bulks.p);
}

/* A bulk endpoint that stopped (a stall, a babble, a transaction error) made to run again, its
 * ring from where the driver is. The device's own halt is the class driver's to clear. */
static void recover_bulk(struct bulk_pipe *p) {
    struct trb event;
    if (do_command(0, TRB_SET_TYPE(TRB_RESET_ENDPOINT) | TRB_SLOT(p->dev->slot) | TRB_ENDPOINT(p->dci), &event) != KERR_OK) {
        return;
    }
    (void)do_command(xring_next(&p->ring) | (p->ring.cycle ? 1u : 0u),
                     TRB_SET_TYPE(TRB_SET_TR_DEQUEUE) | TRB_SLOT(p->dev->slot) | TRB_ENDPOINT(p->dci), &event);
}

/* A bulk transfer's event, waited for as long as a disk may take over one
 * command once threads run (a flash stick erasing takes seconds; SCSI allows
 * thirty). One that never comes is abandoned: the endpoint stopped and its
 * dequeue pointer moved past the transfer, so the next one starts clean. */
static int await_bulk(struct bulk_pipe *p, struct trb *event) {
    uint64_t until = timer_ns() + (waits_unlocked ? BULK_TIMEOUT_NS : EVENT_TIMEOUT_NS);
    struct trb stopped;
    int rc = await_event_until(&(struct usbevents_wanted){USBEVENTS_TRANSFER, p->dev->slot, p->dci}, event, until);
    if (rc == KERR_TIMEDOUT) {
        kprintf("xhci: a bulk transfer to slot %u endpoint %u got no answer; abandoned\n", p->dev->slot, p->dci);
        (void)do_command(0, TRB_SET_TYPE(TRB_STOP_ENDPOINT) | TRB_SLOT(p->dev->slot) | TRB_ENDPOINT(p->dci), &stopped);
        (void)do_command(xring_next(&p->ring) | (p->ring.cycle ? 1u : 0u),
                         TRB_SET_TYPE(TRB_SET_TR_DEQUEUE) | TRB_SLOT(p->dev->slot) | TRB_ENDPOINT(p->dci), &stopped);
    }
    return rc;
}

int xhci_bulk(int pipe, phys_t buffer, uint32_t length, uint32_t *moved) {
    struct bulk_pipe *p = pipe >= 0 && (uint32_t)pipe < bulks.count ? &bulks.p[pipe] : NULL;
    struct trb event;
    uint32_t code;
    int rc;
    if (p == NULL || length == 0 || (buffer % XHCI_BULK_MAX) + length > XHCI_BULK_MAX) {
        return KERR_INVAL;
    }
    if (p->gone) {
        return KERR_NODEV;
    }
    bus_take();
    xring_put(&p->ring, buffer, length, TRB_SET_TYPE(TRB_NORMAL) | TRB_IOC | TRB_ISP);
    ring_doorbell(p->dev->slot, p->dci);
    rc = await_bulk(p, &event);
    code = rc == KERR_OK ? COMPLETION_CODE(event.status) : 0u;
    if (rc == KERR_OK && code != COMPLETION_SUCCESS && code != COMPLETION_SHORT_PACKET) {
        if (halts_the_endpoint(code)) {
            recover_bulk(p);
        }
        rc = code == COMPLETION_STALL ? KERR_PIPE : KERR_IO;
    }
    if (rc == KERR_OK) {
        uint32_t left = event.status & 0xffffffu;
        *moved = left < length ? length - left : 0u;
    }
    bus_give();
    return rc;
}

/* ── isochronous endpoints (plan K10.2: sound; K10.3: pictures) ─────────────
 * A packet every frame, on time or not at all: nothing is retried, and
 * nothing waits. The class driver queues packets a few frames ahead and asks
 * now and then how many have gone (`xhci_isoch_done`); it never waits for
 * one. Each packet is one TRB that asks for an event, started "as soon as
 * possible" (SIA), which leaves the frame numbers to the controller. */
#define ISOCH_PIPES 6u /* three sound devices, each playing and recording */
#define TRB_ISOCH 5u
#define TRB_SIA (1u << 31)
#define EP_TYPE_ISOCH_OUT 1u
#define EP_TYPE_ISOCH_IN 5u
#define COMPLETION_RING_UNDERRUN 14u /* an OUT endpoint's frame came with nothing queued */
#define COMPLETION_RING_OVERRUN 15u  /* an IN endpoint's, with nowhere to put it */

struct isoch_pipe {
    struct enumerated *dev;
    struct xring ring;
    uint32_t dci;
    bool in;
    bool gone;          /* its device was pulled out, or it was closed: the entry and its ring are free */
    uint32_t transactions; /* 1 to 3 a microframe (a camera's wide settings) */
    uint32_t max_packet;   /* of one transaction */
    uint32_t in_flight; /* packets queued and not yet answered for */
    uint32_t finished;  /* answered for since the driver last asked */
    uint16_t asked[XHCI_ISOCH_AHEAD]; /* each packet's length as queued, by its number */
    uint16_t moved[XHCI_ISOCH_AHEAD]; /* and what the controller said moved: for a packet coming in, what the device sent */
    uint32_t queued, answered, told;  /* packet numbers: queued, answered for, and given to the driver */
    uint64_t packets, late, failed; /* sent in all; frames with nothing queued; packets that ended in an error */
};

static struct {
    struct isoch_pipe p[ISOCH_PIPES];
    uint32_t count;
} isochs;

static struct isoch_pipe *isoch_of(uint32_t slot, uint32_t dci) {
    for (uint32_t i = 0; i < isochs.count; i++) {
        if (!isochs.p[i].gone && isochs.p[i].dev->slot == slot && isochs.p[i].dci == dci) {
            return &isochs.p[i];
        }
    }
    return NULL;
}

/* A transfer event that is an isochronous endpoint's, counted: true then.
 * Whoever reads the event ring asks this first, so such an event is never
 * kept for somebody else nor taken for a wait's answer. */
/* The bytes of the packet this event answers for: its length less what the
 * event says was left over, nothing when it failed. */
static void note_what_moved(struct isoch_pipe *p, const struct trb *e, bool ok) {
    uint32_t slot = p->answered % XHCI_ISOCH_AHEAD, left = e->status & 0xffffffu;
    p->moved[slot] = ok && left <= p->asked[slot] ? (uint16_t)(p->asked[slot] - left) : 0u;
    p->answered++;
}

static bool isoch_took(const struct trb *e) {
    struct isoch_pipe *p = TRB_TYPE(e->control) == TRB_EVENT_TRANSFER ? isoch_of(e->control >> 24, (e->control >> 16) & 0x1fu) : NULL;
    uint32_t code = COMPLETION_CODE(e->status);
    if (p == NULL) {
        return false;
    }
    if (code == COMPLETION_RING_UNDERRUN || code == COMPLETION_RING_OVERRUN) {
        p->late++; /* no packet of ours: the frame went by empty */
        return true;
    }
    note_what_moved(p, e, code == COMPLETION_SUCCESS || code == COMPLETION_SHORT_PACKET);
    p->in_flight -= p->in_flight != 0 ? 1u : 0u;
    p->finished++;
    p->packets++;
    p->failed += code != COMPLETION_SUCCESS && code != COMPLETION_SHORT_PACKET ? 1u : 0u;
    return true;
}

/* The endpoint's context: isochronous, no retries, `p->transactions`
 * packets of at most `max_packet` every 2^interval microframes. At high
 * speed the transactions past the first are the context's "max burst"
 * (xHCI 1.0, 6.2.3: bits 12-11 of the descriptor's packet size), and the
 * most a microframe carries is their product. */
static void write_isoch_context(struct enumerated *dev, const struct isoch_pipe *p, uint16_t max_packet, uint8_t interval) {
    uint32_t a_frame = (uint32_t)max_packet * p->transactions;
    void *ic = dev->input_context;
    uint32_t at = p->dci + 1u;
    for (uint32_t w = 0; w < xhci.context_bytes / 4u; w++) {
        *context_word(ic, at, w) = 0;
    }
    *context_word(ic, at, 0) = (uint32_t)interval << 16;
    *context_word(ic, at, 1) = ((p->in ? EP_TYPE_ISOCH_IN : EP_TYPE_ISOCH_OUT) << 3) | ((p->transactions - 1u) << 8) |
                               ((uint32_t)max_packet << 16);
    *context_word(ic, at, 2) = (uint32_t)p->ring.phys | 1u;
    *context_word(ic, at, 3) = (uint32_t)(p->ring.phys >> 32);
    *context_word(ic, at, 4) = a_frame | (a_frame << 16); /* the average packet, and the most a frame carries */
}

static int configure_isoch_endpoint(struct enumerated *dev, const struct isoch_pipe *p, uint16_t max_packet, uint8_t interval) {
    struct trb event;
    void *ic = dev->input_context;
    dev->context_entries = p->dci > dev->context_entries ? p->dci : dev->context_entries;
    *context_word(ic, 0, 0) = 0;
    *context_word(ic, 0, 1) = 1u | (1u << p->dci);
    *context_word(ic, 1, 0) = (*context_word(ic, 1, 0) & ~(0x1fu << 27)) | (dev->context_entries << 27);
    write_isoch_context(dev, p, max_packet, interval);
    __asm__ volatile("fence w, w" : : : "memory");
    return do_command(dev->input_context_phys, TRB_SET_TYPE(TRB_CONFIGURE_ENDPOINT) | TRB_SLOT(dev->slot), &event);
}

static struct isoch_pipe *spare_isoch(void) {
    for (uint32_t i = 0; i < isochs.count; i++) {
        if (isochs.p[i].gone) {
            return &isochs.p[i];
        }
    }
    return isochs.count < ISOCH_PIPES ? &isochs.p[isochs.count] : NULL;
}

int xhci_isoch_open(uint32_t device, uint8_t endpoint, uint16_t max_packet, uint8_t interval) {
    return xhci_isoch_open_wide(device, endpoint, max_packet, 1u, interval);
}

int xhci_isoch_open_wide(uint32_t device, uint8_t endpoint, uint16_t max_packet, uint8_t transactions, uint8_t interval) {
    struct isoch_pipe *p = spare_isoch();
    struct xring ring;
    int rc;
    if (device >= usb.count || !is_there(&usb.dev[device]) || p == NULL) {
        return p == NULL ? KERR_NOMEM : KERR_NOENT;
    }
    if (usbdesc_dci(endpoint) == 0 || max_packet == 0 || max_packet > 1024u || interval > 15u || transactions == 0 ||
        transactions > 3u) {
        return KERR_INVAL;
    }
    ring = p->gone ? p->ring : (struct xring){0};
    *p = (struct isoch_pipe){.dev = &usb.dev[device], .dci = usbdesc_dci(endpoint), .in = (endpoint & 0x80u) != 0, .ring = ring,
                             .transactions = transactions, .max_packet = max_packet};
    if (fresh_ring(&p->ring) != KERR_OK) {
        return KERR_NOMEM;
    }
    bus_take();
    rc = configure_isoch_endpoint(p->dev, p, max_packet, interval);
    bus_give();
    if (rc != KERR_OK) {
        p->gone = p < &isochs.p[isochs.count];
        return rc;
    }
    isochs.count += p == &isochs.p[isochs.count] ? 1u : 0u;
    return (int)(p - isochs.p);
}

static struct isoch_pipe *isoch_pipe_of(int pipe) {
    struct isoch_pipe *p = pipe >= 0 && (uint32_t)pipe < isochs.count ? &isochs.p[pipe] : NULL;
    return p != NULL && !p->gone ? p : NULL;
}

/* The Isoch TRB's "transfer last burst packet count" (control bits 16-19):
 * how many packets the microframe's one burst has, less one. One
 * transaction a microframe: 0, as it always was. */
static uint32_t last_burst_of(const struct isoch_pipe *p, uint32_t length) {
    uint32_t packets = length == 0 ? 1u : (length + p->max_packet - 1u) / p->max_packet;
    return (packets - 1u) << 16;
}

int xhci_isoch_queue(int pipe, phys_t buffer, uint32_t length) {
    struct isoch_pipe *p = isoch_pipe_of(pipe);
    if (p == NULL) {
        return KERR_NODEV;
    }
    if (length > p->max_packet * p->transactions || (buffer % 4096u) + length > 4096u) {
        return KERR_INVAL;
    }
    if (p->in_flight >= XHCI_ISOCH_AHEAD) {
        return KERR_AGAIN;
    }
    bus_take();
    xring_put(&p->ring, buffer, length, TRB_SET_TYPE(TRB_ISOCH) | TRB_IOC | TRB_SIA | (p->in ? TRB_ISP : 0u) | last_burst_of(p, length));
    p->asked[p->queued++ % XHCI_ISOCH_AHEAD] = (uint16_t)length;
    p->in_flight++;
    ring_doorbell(p->dev->slot, p->dci);
    bus_give();
    return KERR_OK;
}

/* What the controller has written since anybody looked, sorted: an
 * isochronous endpoint's events counted, the others kept for the poll. */
static void sort_new_events(void) {
    struct trb e;
    for (uint32_t i = 0; i < POLL_EVENTS_MAX && event_waiting() && next_event(&e) == KERR_OK; i++) {
        if (!isoch_took(&e)) {
            keep_for_its_owner(&e);
        }
    }
}

uint32_t xhci_isoch_done(int pipe) {
    struct isoch_pipe *p = isoch_pipe_of(pipe);
    uint32_t done;
    if (p == NULL) {
        return 0;
    }
    bus_take();
    sort_new_events();
    done = p->finished;
    p->finished = 0;
    bus_give();
    return done;
}

uint32_t xhci_isoch_received(int pipe, uint16_t *bytes, uint32_t max) {
    struct isoch_pipe *p = isoch_pipe_of(pipe);
    uint32_t n = 0;
    if (p == NULL) {
        return 0;
    }
    bus_take();
    sort_new_events();
    for (; n < max && p->told != p->answered; n++) {
        bytes[n] = p->moved[p->told++ % XHCI_ISOCH_AHEAD];
    }
    p->finished = 0;
    bus_give();
    return n;
}

void xhci_isoch_close(int pipe) {
    struct isoch_pipe *p = isoch_pipe_of(pipe);
    struct trb event;
    if (p == NULL) {
        return;
    }
    bus_take();
    (void)do_command(0, TRB_SET_TYPE(TRB_STOP_ENDPOINT) | TRB_SLOT(p->dev->slot) | TRB_ENDPOINT(p->dci), &event);
    sort_new_events();
    p->gone = true;
    bus_give();
}

void xhci_isoch_counts(int pipe, uint64_t *packets, uint64_t *late, uint64_t *failed) {
    const struct isoch_pipe *p = pipe >= 0 && (uint32_t)pipe < isochs.count ? &isochs.p[pipe] : NULL;
    *packets = p != NULL ? p->packets : 0;
    *late = p != NULL ? p->late : 0;
    *failed = p != NULL ? p->failed : 0;
}

/* One transfer for the buffer at `buffer`: IOC alone, so each TRB makes
 * exactly one event, short or not, and the transfers in flight stay
 * PIPE_TRANSFERS. */
static void pipe_queue(struct pipe *p, phys_t buffer) {
    xring_put(&p->ring, buffer, p->length, TRB_SET_TYPE(TRB_NORMAL) | TRB_IOC);
}

/* Every enumerated device and every pipe forgotten, and polling off, as
 * before the first enumeration (xhci_restart). */
static void forget_the_devices(void) {
    for (uint32_t i = 0; i < XHCI_DEVICES; i++) {
        usb.dev[i] = (struct enumerated){0};
    }
    usb.count = 0, usb.done = false;
    for (uint32_t i = 0; i < XHCI_PIPES; i++) {
        pipes.p[i] = (struct pipe){0};
    }
    pipes.count = 0, pipes.polling = false;
    for (uint32_t i = 0; i < BULK_PIPES; i++) {
        bulks.p[i] = (struct bulk_pipe){0};
    }
    bulks.count = 0;
}

int xhci_poll_start(void) {
    if (pipes.polling) {
        return KERR_BUSY;
    }
    drain_events();
    for (uint32_t i = 0; i < pipes.count; i++) {
        if (pipes.p[i].gone) {
            continue;
        }
        for (uint32_t t = 0; t < PIPE_TRANSFERS; t++) {
            pipe_queue(&pipes.p[i], pipes.p[i].data_phys + t * pipes.p[i].stride);
        }
        ring_doorbell(pipes.p[i].dev->slot, pipes.p[i].dci);
    }
    pipes.polling = true;
    return pipes.count == 0 ? KERR_NOENT : KERR_OK;
}

static struct pipe *pipe_of(uint32_t slot, uint32_t dci) {
    for (uint32_t i = 0; i < pipes.count; i++) {
        if (!pipes.p[i].gone && pipes.p[i].dev->slot == slot && pipes.p[i].dci == dci) {
            return &pipes.p[i];
        }
    }
    return NULL;
}

/* The buffer the completed TRB carried, from the TRB itself; false when the
 * event names a TRB outside the ring or a buffer outside the pipe's page
 * (a controller's word is checked like any other input). */
static bool buffer_of(const struct pipe *p, uint64_t trb_phys, phys_t *buffer) {
    uint64_t off = trb_phys - p->ring.phys, in_data;
    if (trb_phys < p->ring.phys || off >= RING_ENTRIES * sizeof(struct trb) ||
        off % sizeof(struct trb) != 0) {
        return false;
    }
    *buffer = p->ring.trbs[off / sizeof(struct trb)].parameter;
    in_data = *buffer - p->data_phys;
    return *buffer >= p->data_phys && in_data < PIPE_TRANSFERS * p->stride && in_data % p->stride == 0;
}

/* A transfer event for an interrupt endpoint: the report handed on and the
 * buffer queued again. An error halts the endpoint (the controller already
 * has); it is said once and counted, and the endpoint is left alone. */
static uint32_t take_transfer(const struct trb *e, xhci_report_fn fn, void *ctx) {
    struct pipe *p = pipe_of(e->control >> 24, (e->control >> 16) & 0x1fu);
    uint32_t code = COMPLETION_CODE(e->status), remaining = e->status & 0xffffffu;
    phys_t buffer = 0;
    if (isoch_took(e)) {
        return 0;
    }
    if (p == NULL) {
        struct usbevent other = as_usbevent(e);
        usbevents_keep(&kept_for_waits, &other); /* a bulk endpoint's, or endpoint 0's: its wait's to have */
        return 0;
    }
    if (p->halted || !buffer_of(p, e->parameter, &buffer)) {
        return 0; /* an event that matches no transfer of ours */
    }
    if (code != COMPLETION_SUCCESS && code != COMPLETION_SHORT_PACKET) {
        p->halted = true;
        pipes.halts++;
        kprintf("xhci: slot %u endpoint %u stopped, completion code %u\n", p->dev->slot, p->dci, code);
        return 0;
    }
    fn(ctx, (uint32_t)(p - pipes.p), p->data + (buffer - p->data_phys),
       remaining < p->length ? p->length - remaining : 0u);
    pipe_queue(p, buffer);
    ring_doorbell(p->dev->slot, p->dci);
    return 1;
}

/* The next event for the poll: the oldest of those kept while something else was waited for, then
 * what the controller has written. False when there is none. */
static bool next_for_the_poll(struct trb *out) {
    struct usbevent kept;
    if (usbevents_take(&kept_events, &kept)) {
        *out = (struct trb){.parameter = kept.parameter, .status = kept.status, .control = kept.control};
        return true;
    }
    return event_waiting() && next_event(out) == KERR_OK;
}

uint32_t xhci_poll(xhci_report_fn fn, void *ctx) {
    struct trb e;
    uint32_t reports = 0;
    for (uint32_t i = 0; pipes.polling && i < POLL_EVENTS_MAX; i++) {
        if (!next_for_the_poll(&e)) {
            break;
        }
        if (TRB_TYPE(e.control) == TRB_EVENT_TRANSFER) {
            reports += take_transfer(&e, fn, ctx);
        } else if (TRB_TYPE(e.control) != TRB_EVENT_PORT) { /* a plug or unplug is the watch thread's look to find */
            keep_for_its_owner(&e); /* a command's completion: its sender waits for it */
        }
    }
    return reports;
}

/* ── what a hub on a root port has ─────────────────────────────────────── */

/* ── devices that come and go (plan K10.1) ─────────────────────────────── */

#define TRB_DISABLE_SLOT 10u

/* Root ports with something new on them at the last look, and those whose
 * device would not enumerate (left alone until it goes). Bit n: port n. */
static uint32_t roots_seen, roots_failed;

/* The last look saw something new on a port and left it for the next look
 * (a plug bounces, so a device is taken the second time it is seen). */
static bool seen_and_not_taken;

bool xhci_rescan_left_something(void) {
    return seen_and_not_taken;
}

/* What one look found, told to the class drivers once the bus is let go
 * (they take it themselves to open their pipes): those that went, then
 * those that came. */
static struct {
    uint32_t went[XHCI_DEVICES], came[XHCI_DEVICES];
    uint32_t went_count, came_count;
} found;

static void note_went(const struct enumerated *dev) {
    if (found.went_count < XHCI_DEVICES) {
        found.went[found.went_count++] = (uint32_t)(dev - usb.dev);
    }
}

static void note_came(const struct enumerated *dev) {
    if (found.came_count < XHCI_DEVICES) {
        found.came[found.came_count++] = (uint32_t)(dev - usb.dev);
    }
}

static struct enumerated *known_at(uint32_t root_port, uint32_t route) {
    for (uint32_t i = 0; i < usb.count; i++) {
        struct enumerated *dev = &usb.dev[i];
        if (is_there(dev) && dev->root_port == root_port && dev->route == route) {
            return dev;
        }
    }
    return NULL;
}

/* A device is gone: noted for its class driver, its pipes dead, its slot
 * given back to the controller, its entry free. */
static void drop_device(struct enumerated *dev) {
    struct trb event;
    kprintf("xhci: %04x:%04x left port %u (route %05x)\n", dev->info.vendor, dev->info.product, dev->root_port,
            dev->route);
    note_went(dev);
    for (uint32_t i = 0; i < pipes.count; i++) {
        pipes.p[i].gone = pipes.p[i].gone || pipes.p[i].dev == dev;
    }
    for (uint32_t i = 0; i < bulks.count; i++) {
        bulks.p[i].gone = bulks.p[i].gone || bulks.p[i].dev == dev;
    }
    for (uint32_t i = 0; i < isochs.count; i++) {
        isochs.p[i].gone = isochs.p[i].gone || isochs.p[i].dev == dev;
    }
    (void)do_command(0, TRB_SET_TYPE(TRB_DISABLE_SLOT) | TRB_SLOT(dev->slot), &event);
    dev->gone = true;
}

/* A device pulled out of a hub's port, and when it was a hub itself
 * everything that was behind it (their routes begin with its own), those
 * first. How many went. */
static uint32_t drop_with_what_is_behind(struct enumerated *dev) {
    uint32_t mask = (1u << (4u * dev->tier)) - 1u, dropped = 1;
    for (uint32_t i = 0; i < usb.count; i++) {
        struct enumerated *behind = &usb.dev[i];
        if (is_there(behind) && behind->root_port == dev->root_port && behind->tier > dev->tier &&
            (behind->route & mask) == dev->route) {
            drop_device(behind);
            dropped++;
        }
    }
    drop_device(dev);
    return dropped;
}

/* Every device reached through a root port that has nothing connected any
 * more: the device on it, and what was behind it when it was a hub. */
static uint32_t drop_what_left_the_roots(void) {
    uint32_t dropped = 0;
    for (uint32_t i = 0; i < usb.count; i++) {
        struct enumerated *dev = &usb.dev[i];
        if (is_there(dev) && (rd32(xhci.op, OP_PORTSC(dev->root_port)) & PORTSC_CCS) == 0) {
            drop_device(dev);
            dropped++;
        }
    }
    return dropped;
}

/* A device new on a root port, once it has been seen there at two looks
 * running (a plug bounces): the port reset when it did not enable by
 * itself, as a USB 2 port does not, and the device enumerated. */
static uint32_t take_a_root_port(uint32_t n) {
    struct enumerated *dev = spare_entry();
    uint32_t bit = 1u << n;
    if ((roots_seen & bit) == 0 || dev == NULL) {
        roots_seen |= bit;
        seen_and_not_taken = true;
        return 0;
    }
    for (uint32_t tries = 0; tries < 3u && (rd32(xhci.op, OP_PORTSC(n)) & PORTSC_PED) == 0; tries++) {
        (void)reset_one_port_once(n);
    }
    if (enumerate_port(n, dev) != KERR_OK) {
        kprintf("xhci: what came to port %u would not enumerate\n", n);
        *dev = (struct enumerated){0};
        roots_failed |= bit;
        return 0;
    }
    entry_taken(dev);
    kprintf("xhci: %04x:%04x came to port %u, speed %u\n", dev->info.vendor, dev->info.product, n, dev->speed);
    note_came(dev);
    return 1;
}

static uint32_t take_what_came_to_the_roots(void) {
    uint32_t came = 0;
    for (uint32_t n = 1; n <= xhci.ports && n < 32u; n++) {
        bool connected = (rd32(xhci.op, OP_PORTSC(n)) & PORTSC_CCS) != 0;
        if (!connected) {
            roots_seen &= ~(1u << n);
            roots_failed &= ~(1u << n);
        } else if (known_at(n, 0) == NULL && (roots_failed & (1u << n)) == 0) {
            came += take_a_root_port(n);
        }
    }
    return came;
}

/* A hub that came after the boot made ready: configured, its ports powered. */
static void ready_a_new_hub(struct enumerated *hub) {
    struct usbhub_descriptor d;
    if (hub->info.device_class == USB_CLASS_HUB && hub->tier < USBHUB_TIERS_MAX && !hub->hub_ready &&
        (hub->failed_ports & 1u) == 0 && configure_the_hub(hub, &d) != KERR_OK) {
        hub->failed_ports |= 1u; /* bit 0, which no port has: it would not be configured */
        kprintf("xhci: the hub that came to port %u would not be configured\n", hub->root_port);
    }
}

/* **A hub's port rested**: its power taken away, so the device on it starts
 * again as if it had been pulled out and put back. For a device that has
 * stopped answering and that a bus reset does not bring back: an EasySMX
 * X20 pad left unconfigured for some seconds (while the board starts, say)
 * refuses every request until it loses its power (seen 2026-12-30). Once
 * for each plugging in, so a device that is simply broken is not rested
 * for ever; a hub that does not switch its ports' power changes nothing. */
static int rest_a_port(struct enumerated *hub, uint32_t port) {
    uint32_t bit = 1u << port;
    if ((hub->rested_ports & bit) != 0u) {
        return KERR_AGAIN;
    }
    hub->rested_ports |= bit;
    hub->resting_ports |= bit;
    kprintf("xhci: hub route %05x port %u is rested: what is on it does not answer\n", hub->route, port);
    return hub_port_feature(hub, USB_CLEAR_FEATURE, USBHUB_FEATURE_PORT_POWER, port);
}

/* A port seen empty: one that was resting has its power again, and one
 * whose device was pulled out by hand may be rested for the next. */
static void end_a_ports_rest(struct enumerated *hub, uint32_t port) {
    uint32_t bit = 1u << port;
    if ((hub->resting_ports & bit) == 0u) {
        hub->rested_ports &= ~bit;
        return;
    }
    hub->resting_ports &= ~bit;
    (void)hub_port_feature(hub, USB_SET_FEATURE, USBHUB_FEATURE_PORT_POWER, port);
}

/* One port of a hub looked at: what was there and is not is dropped; what
 * is there and was not, at two looks running, is enumerated. */
static uint32_t look_at_a_hub_port(struct enumerated *hub, uint32_t port) {
    uint32_t status = 0, change = 0, route = 0, bit = 1u << port;
    struct enumerated *dev;
    if (hub_port_status(hub, port, &status, &change) != KERR_OK ||
        !usbhub_route(hub->route, hub->tier, port, &route)) {
        return 0;
    }
    dev = known_at(hub->root_port, route);
    if (dev != NULL && (change & USBHUB_CHANGE_CONNECTION) != 0u) {
        /* It went and came back between two looks (a Wi-Fi adapter starting its firmware does, in
         * well under a second): what is there now is another device, to be met as new. */
        (void)hub_port_feature(hub, USB_CLEAR_FEATURE, USBHUB_FEATURE_C_PORT_CONNECTION, port);
        hub->seen_ports &= ~bit;
        return drop_with_what_is_behind(dev);
    }
    if ((status & USBHUB_STATUS_CONNECTION) == 0u) {
        hub->seen_ports &= ~bit;
        hub->failed_ports &= ~bit;
        end_a_ports_rest(hub, port);
        return dev != NULL ? drop_with_what_is_behind(dev) : 0u;
    }
    if (dev != NULL || (hub->failed_ports & bit) != 0) {
        return 0;
    }
    if ((hub->seen_ports & bit) == 0) {
        hub->seen_ports |= bit;
        seen_and_not_taken = true;
        return 0;
    }
    dev = enumerate_hub_port(hub, port);
    if (dev == NULL) {
        hub->failed_ports |= bit;
        (void)rest_a_port(hub, port);
        return 0;
    }
    note_came(dev);
    return 1;
}

uint32_t xhci_rescan(const struct xhci_watch *w) {
    uint32_t changes;
    if (!xhci.running || !usb.done || restarting) {
        return 0;
    }
    found.went_count = found.came_count = 0;
    seen_and_not_taken = false;
    bus_take();
    if (restarting) { /* a restart began while this waited for the bus */
        bus_give();
        return 0;
    }
    changes = drop_what_left_the_roots() + take_what_came_to_the_roots();
    for (uint32_t i = 0; i < usb.count; i++) {
        struct enumerated *hub = &usb.dev[i];
        if (!is_there(hub)) {
            continue;
        }
        ready_a_new_hub(hub);
        for (uint32_t p = 1; hub->hub_ready && is_there(hub) && p <= hub->hub_ports && p < 32u; p++) {
            changes += look_at_a_hub_port(hub, p);
        }
    }
    bus_give();
    for (uint32_t i = 0; i < found.went_count; i++) {
        w->went(found.went[i]);
    }
    for (uint32_t i = 0; i < found.came_count; i++) {
        w->came(found.came[i]);
    }
    return changes;
}

int xhci_rest(uint32_t device) {
    struct enumerated *dev, *hub;
    uint32_t shift;
    int rc = KERR_NOENT;
    if (device >= usb.count || !is_there(&usb.dev[device]) || usb.dev[device].tier == 0u) {
        return KERR_NOENT;
    }
    dev = &usb.dev[device];
    shift = 4u * (dev->tier - 1u);
    bus_take();
    hub = known_at(dev->root_port, dev->route & ~(0xfu << shift));
    if (hub != NULL && hub->hub_ready) {
        rc = rest_a_port(hub, (dev->route >> shift) & 0xfu);
    }
    bus_give();
    return rc;
}

int xhci_hub_ports(uint32_t *status, uint32_t max) {
    struct enumerated *hub = &usb.dev[0];
    uint32_t change = 0;
    int rc = KERR_OK;
    if (usb.count == 0 || pipes.polling || !hub->hub_ready) {
        return usb.count == 0 || !hub->hub_ready ? KERR_NODEV : KERR_BUSY;
    }
    for (uint32_t p = 1; rc == KERR_OK && p <= hub->hub_ports && p <= max; p++) {
        rc = hub_port_status(hub, p, &status[p - 1u], &change);
        status[p - 1u] |= change << 16;
    }
    return rc != KERR_OK ? rc : (int)hub->hub_ports;
}
