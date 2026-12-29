#include "drivers/nvme.h"

#include "arch/riscv/mmu.h"
#include "arch/riscv/plic.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/console.h"
#include "core/errno.h"
#include "drivers/nvme_io.h"
#include "drivers/pci.h"
#include "kernel/irq.h"
#include "kernel/irqwait.h"
#include "kernel/mem.h"

/* Controller registers, in BAR0. */
#define NVME_CAP 0x00u      /* capabilities, 64-bit */
#define NVME_CC 0x14u       /* configuration */
#define NVME_CSTS 0x1cu     /* status */
#define NVME_INTMS 0x0cu    /* interrupt mask set — write 1s to mask */
#define NVME_INTMC 0x10u    /* interrupt mask clear — write 1s to unmask */
#define NVME_AQA 0x24u      /* admin queue attributes */
#define NVME_ASQ 0x28u      /* admin submission queue address */
#define NVME_ACQ 0x30u      /* admin completion queue address */
#define NVME_DOORBELL 0x1000u

#define CC_ENABLE 1u
#define CC_IOSQES_SHIFT 16u  /* log2 of a submission entry: 64 bytes */
#define CC_IOCQES_SHIFT 20u  /* log2 of a completion entry: 16 bytes */
#define CSTS_READY 1u
#define CSTS_FATAL 2u

/* Admin commands. */
#define ADMIN_CREATE_SQ 0x01u
#define ADMIN_CREATE_CQ 0x05u
#define ADMIN_IDENTIFY 0x06u
#define ADMIN_GET_LOG_PAGE 0x02u
#define LOG_HEALTH 0x02u /* SMART / Health Information */

#define ONCS_DSM 4u           /* Identify Controller ONCS bit 2: DSM supported */
#define IDENTIFY_ONCS 520u    /* offset of ONCS, 16 bits */
#define IDENTIFY_MDTS 77u     /* max transfer: 2^n minimum pages, 0 = no limit */
#define IDENTIFY_DLFEAT 33u   /* namespace: what a deallocated block reads as */
#define DLFEAT_READS_ZERO 1u  /* bits 2:0 = 001b */

#define QUEUE_ENTRIES 32u
#define ADMIN_QUEUE 0u
#define IO_QUEUE 1u

#define READY_SPINS 10000000u
/* Generous on purpose: this is the sleep's deadline, not the command's. An
 * NVMe command that has not completed in two seconds has failed, and the
 * spin loop below is what decides that — the deadline only has to be longer
 * than a slow transfer so a working device is never reported as missing its
 * interrupt. */
#define COMMAND_TIMEOUT_NS 2000000000ull

/* **Quiets the pin, which is the whole job of this callback.**
 *
 * An NVMe legacy pin is level-triggered and stays asserted until the
 * completion is *consumed* — and consuming it means advancing the head
 * doorbell, which only the waiter can do, after it has read the entry. So a
 * handler that merely notes the firing leaves the line up, the controller
 * re-raises immediately, and the trap is re-entered before the waiter ever
 * runs again: the machine takes one interrupt for ever and does nothing
 * else. That is exactly how the first attempt at this hung, with the source
 * number on the wire and nothing after it.
 *
 * Masking vector 0 here breaks that loop. `submit` unmasks before each
 * command, so the mask is always lifted by whoever is about to need it, and
 * a mask left behind by an abandoned command heals on the next one rather
 * than disabling the device for ever.
 *
 * **This is not sufficient on this board**, and the reason is worth having
 * before anyone tries again. The drive's pin does not reach the PLIC: the
 * JH7110's PCIe controller aggregates `INTA`–`INTD` and MSI into *one*
 * source — 57, which is the single cell its node declares, and that number
 * is right. But the controller latches the condition in its own status
 * register, and the PLIC line stays asserted until *that* is cleared. So
 * masking the drive's vector 0, as below, quiets the drive and leaves the
 * bridge asserting. Enabling source 57 then takes one interrupt for ever.
 *
 * Finishing it means driving the controller's interrupt demultiplexer — the
 * PLDA XpressRICH `ISTATUS_LOCAL` / `ISTATUS_MSI` family — which is a
 * separate piece of work from converting this driver, and is why the switch
 * below defaults off. `minikern.nvmeirqprobe` reports the number without
 * enabling it, which is how that number was read without a third storm.
 *
 * It writes, which `irqwait.h` describes as a read — the SD driver's handler
 * does the same thing for the same reason (`put(DW_RINTSTS, ...)`): a device
 * whose interrupt is not acknowledged in the handler cannot be waited on at
 * all. The contract that matters is the one the header gives next: do not
 * take the kernel lock, which this does not. */
static uint32_t quiet_the_pin(void);

/* The completion wait's state. Declared here rather than beside the function
 * that arms it because `submit` below is the user, and this file reads top to
 * bottom; the reasoning for the whole mechanism is on `nvme_use_interrupts`. */
static struct irqwait nvme_done;
static bool nvme_irq_armed;
static bool nvme_probe_only;
static bool nvme_said_how_the_first_went;
static bool nvme_handler_spoke;

void nvme_irq_probe_only(bool on) {
    nvme_probe_only = on;
}
static uint64_t nvme_interrupts_missed;


/* The largest transfer this driver will issue in one command, in bytes: what
 * one list page can describe, less the partial first page. */
#define MAX_TRANSFER_BYTES ((uint64_t)NVME_PRP_ENTRIES * NVME_PAGE_BYTES)

/* One queue pair. */
struct nvme_queue {
    struct nvme_command *sq;
    struct nvme_completion *cq;
    phys_t sq_phys;
    phys_t cq_phys;
    uint16_t sq_tail;
    uint16_t cq_head;
    bool phase;      /* what a *new* completion's phase bit will be */
    uint32_t id;
};

static struct {
    volatile uint32_t *regs;
    struct pci_device pci;
    struct nvme_queue admin;
    struct nvme_queue io;
    uint32_t doorbell_stride;
    uint64_t blocks;
    uint32_t block_size;
    uint64_t min_page;      /* CAP.MPSMIN: the unit MDTS counts in */
    uint64_t max_transfer;  /* bytes one command may move: MDTS, or our PRP list */
    char model[41];
    uint16_t next_command_id;
    bool up;
    bool can_deallocate;   /* ONCS says Dataset Management is there */
    bool dealloc_zeroes;   /* DLFEAT says a deallocated block reads as zeroes */
} nvme;

/* The I/O command path (nvme_io.h), defined with its list pages below;
 * identify fills in what it learns about the drive. */
static struct nvme_io io_path;

static void write_reg(uint32_t off, uint32_t v) {
    nvme.regs[off / 4u] = v;
}

static uint32_t nvme_plic_source;

static uint32_t quiet_the_pin(void) {
    /* **The device first, the bridge second.** The controller aggregates
     * INTA-INTD into one PLIC source and latches which fired; clearing that
     * latch while this device is still asserting simply sets it again. So
     * the drive's vector is masked here, which drops its pin, and only then
     * is the bridge's latch cleared. Reversing these two is the difference
     * between a working wait and a machine that takes one interrupt for
     * ever — which is how this arrived at two functions. */
    /* **Masked at the interrupt controller, because nothing else can drop
     * the line here.**
     *
     * A pin-based NVMe interrupt is deasserted when the completion is
     * *consumed* — when the head doorbell moves — and only the waiter can
     * do that, after it has read the entry. Masking the drive's vector was
     * tried and is not enough: a pending assertion survives it. Clearing
     * the bridge's latch was tried and is not enough either: the drive
     * re-asserts and it latches again. Both of those were a boot each.
     *
     * So the source is masked at the PLIC, which is the one thing that
     * cannot be re-asserted from outside, and `submit` re-enables it once
     * the completion has been taken off the ring. That is the ordinary
     * treatment of a level-triggered line shared by a whole bridge, and it
     * is what this should have been from the start. */
    irq_mask_when_completed(nvme_plic_source); /* not plic_disable: see irq.h */
    write_reg(NVME_INTMS, 1u);
    {
        uint32_t intx = pci_bridge_intx_clear();
        /* **Once, and only to establish that this runs at all.** The wait
         * region does not terminate although it spins against a deadline,
         * and the two explanations — the handler never runs, or it runs and
         * something after it does not return — want opposite
         * investigations. One line, guarded, cannot flood even if this is
         * being re-entered. */
        if (!nvme_handler_spoke) {
            nvme_handler_spoke = true;
            kprintf("nvme: the handler ran; intx %x\n", intx);
        }
        return intx;
    }
}

static uint32_t read_reg(uint32_t off) {
    return nvme.regs[off / 4u];
}

static void write_reg64(uint32_t off, uint64_t v) {
    write_reg(off, (uint32_t)v);
    write_reg(off + 4u, (uint32_t)(v >> 32));
}

/* The doorbell for a queue's submission tail or completion head. The stride
 * comes from the controller's capabilities, because an implementation may
 * space them further apart than the minimum. */
static void ring(uint32_t queue, bool completion, uint16_t value) {
    uint32_t off = NVME_DOORBELL + (2u * queue + (completion ? 1u : 0u)) * nvme.doorbell_stride;
    write_reg(off, value);
}

/* Two pages for a queue pair, which is more than 32 entries of either kind
 * needs and keeps each ring page-aligned — a requirement for the addresses
 * handed to the controller. */
static int build_queue(struct nvme_queue *q, uint32_t id) {
    phys_t sq = 0, cq = 0;
    int rc = mem_alloc_pages(1, 1, &sq);
    rc = rc != KERR_OK ? rc : mem_alloc_pages(1, 1, &cq);
    if (rc != KERR_OK) {
        return rc;
    }
    /* **This driver already kept the bus addresses separately** — `sq_phys`
     * and `cq_phys` below — so only the kernel's own view needed changing.
     * The separation was there for the controller's sake and happens to be
     * exactly what an un-mapped kernel needs. */
    q->sq = (struct nvme_command *)mmu_phys_to_virt(sq);
    q->cq = (struct nvme_completion *)mmu_phys_to_virt(cq);
    q->sq_phys = sq;
    q->cq_phys = cq;
    q->sq_tail = 0;
    q->cq_head = 0;
    q->id = id;
    /* A completion's phase starts at 1 because the rings start zeroed: the
     * controller writes 1 into the first pass's entries. */
    q->phase = true;
    for (uint32_t i = 0; i < 4096u; i++) {
        ((volatile uint8_t *)q->sq)[i] = 0;
        ((volatile uint8_t *)q->cq)[i] = 0;
    }
    return KERR_OK;
}

/* Completions at the head that named another command: with one command in
 * flight (nvme_io.h) this must stay 0, and anything else means two waiters
 * shared the queue — a detector, kept so a regression is counted, not
 * guessed at from corrupted blocks. */
static uint64_t nvme_completion_mismatches;

/* Moves the queue's head past the entry just read and tells the controller,
 * which is what drops a pin-based interrupt; the source the handler masked
 * is let back in here, so an interrupt between two commands is delivered. */
static void consume_head(struct nvme_queue *q) {
    q->cq_head = (uint16_t)((q->cq_head + 1u) % QUEUE_ENTRIES);
    /* The expected phase inverts when the ring wraps — the detail a driver
     * that works for 32 commands and hangs on the 33rd has got wrong. */
    q->phase = q->cq_head == 0 ? !q->phase : q->phase;
    ring(q->id, true, q->cq_head);
    if (nvme_irq_armed) {
        plic_enable(nvme_plic_source);
    }
}

/* Watches the head for command `id`'s completion and consumes it. **An
 * entry naming another command is consumed and refused** (`KERR_IO`,
 * counted), never taken as this one's: answering a waiter with somebody
 * else's status is how a write that has not happened reads as done. */
/* What `completion_arrived` watches: the entry at the queue's head, and the
 * phase and command id a completion of this command will carry. */
struct completion_watch {
    const volatile struct nvme_completion *entry;
    bool phase;
    uint16_t id;
};

static bool completion_arrived(const void *ctx) {
    const struct completion_watch *w = ctx;
    __asm__ volatile("fence r, r" : : : "memory");
    return nvme_completion_state(w->entry, w->phase, w->id) != NVME_CQ_EMPTY;
}

/* **An I/O command's polled wait lets the kernel lock go.** With the
 * interrupt off (the default: the bridge's INTx cannot be demultiplexed
 * yet), `take_completion` spun on the queue with the lock held, and a
 * program load is ~80 commands of 256 KiB: `/proc/klock` measured a 269 ms
 * hold while services started, and every interrupt waited behind it — pings
 * at 750 ms for the first minute after boot (2026-12-16, docs/STABILITY.md
 * K2). The I/O path holds the device lock from building a command to
 * consuming its completion (`nvme_io.c`), which is what makes letting the
 * kernel lock go safe — the interrupt mode already does. The admin queue is
 * left as it was: it runs at boot, before anything else could use the time. */
static void wait_unlocked_for(struct nvme_queue *q, uint16_t id) {
    struct completion_watch w = {.entry = &q->cq[q->cq_head], .phase = q->phase, .id = id};
    (void)irqwait_poll(completion_arrived, &w, COMMAND_TIMEOUT_NS);
}

static int take_completion(struct nvme_queue *q, uint16_t id, uint32_t *result) {
    volatile struct nvme_completion *c = &q->cq[q->cq_head];
    for (uint32_t spin = 0; spin < READY_SPINS; spin++) {
        enum nvme_completion_state state;
        uint16_t status;
        __asm__ volatile("fence r, r" : : : "memory");
        state = nvme_completion_state(c, q->phase, id);
        if (state == NVME_CQ_EMPTY) {
            continue;
        }
        status = (uint16_t)(c->status >> 1);
        if (result != NULL) {
            *result = c->result;
        }
        consume_head(q);
        if (state == NVME_CQ_FOREIGN) {
            nvme_completion_mismatches++;
            return KERR_IO;
        }
        return status == 0 ? KERR_OK : KERR_IO;
    }
    return KERR_TIMEDOUT;
}

uint64_t nvme_completion_mismatches_count(void) {
    return nvme_completion_mismatches;
}

/* Submits one command and waits for its completion.
 *
 * Synchronous: the caller cannot proceed without the answer. **One caller
 * at a time** — the wait below can let the kernel lock go, so the I/O path
 * holds `nvme_io`'s lock around this (nvme_io.h), and the completion is
 * still checked against the command id (`take_completion`). */
static int submit(struct nvme_queue *q, const struct nvme_command *cmd, uint32_t *result) {
    uint16_t id = nvme.next_command_id++;
    q->sq[q->sq_tail] = *cmd;
    q->sq[q->sq_tail].command_id = id;
    q->sq_tail = (uint16_t)((q->sq_tail + 1u) % QUEUE_ENTRIES);
    __asm__ volatile("fence w, w" : : : "memory");
    /* **Stale firings are forgotten before the doorbell, not after it.**
     *
     * A legacy-pin device holds its line asserted until the completion is
     * consumed, and the completion is consumed by the loop below advancing
     * the head — so between the wait returning and the head moving, the PLIC
     * can re-raise and set `fired` again. Clearing it here rather than after
     * the transfer means the next wait cannot return immediately on the
     * last transfer's echo and then find no completion in the ring. */
    if (nvme_irq_armed && !nvme_said_how_the_first_went) {
        /* **Which side of the wait the hang is on.**
         *
         * `irqwait_wait` spins against a deadline and cannot hang, yet the
         * report after it never appears — so either the first command is
         * never submitted, or the hart is re-entering the trap and the spin
         * never advances. This says which, and the two want opposite
         * investigations. */
        kprintf("nvme: submitting the first waited command\n");
    }
    irqwait_rearm(&nvme_done);
    /* **Unmasked per command, not once at arming.** The handler masks to
     * stop a level-triggered pin re-raising, so something has to lift it;
     * doing it here makes the lift belong to the command that needs it and
     * makes a mask left over from an abandoned command self-healing. */
    if (nvme_irq_armed) {
        write_reg(NVME_INTMC, 1u);
        /* **And the PLIC source, for the same reason.** It was re-enabled
         * only after a completion was consumed — so a stale assertion that
         * fired the handler at arming (the bridge's line is pending before
         * the kernel looks) masked it, and the first command's interrupt
         * could never arrive: it timed out, every boot. */
        plic_enable(nvme_plic_source);
    }
    ring(q->id, false, q->sq_tail);
    /* **The interrupt ends the sleep; the phase bit remains the truth.**
     *
     * The loop below is unchanged and still decides whether a completion is
     * there. All the wait does is stop this hart spinning — and therefore
     * stop it holding the kernel lock — for the length of the transfer. A
     * timeout is not an error here: it falls into the same loop and the
     * command still completes, just as slowly as before. That is what makes
     * this safe to add to a working driver, and `irqwait_counts` is what
     * says whether it is actually helping. */
    if (nvme_irq_armed) {
        int waited = irqwait_wait(&nvme_done, COMMAND_TIMEOUT_NS);
        if (waited != KERR_OK) {
            nvme_interrupts_missed++;
        }
        /* **Once, for the first command only.** Whether the very first
         * interrupt-driven command was woken or fell back to its timeout is
         * the one fact that separates "the source and the demultiplexer are
         * right" from "something else is". Printing it per command would
         * flood; printing it at the end of the boot is no use when the boot
         * does not reach the end, which is exactly the case being
         * diagnosed. */
        if (!nvme_said_how_the_first_went) {
            nvme_said_how_the_first_went = true;
            kprintf("nvme: the first waited command was %s (intx %u)\n",
                    waited == KERR_OK ? "woken" : "left to its timeout", nvme_done.status);
        }
    } else if (q == &nvme.io) {
        wait_unlocked_for(q, id);
    }
    return take_completion(q, id, result);
}

/* ── waiting for a completion instead of watching for one ──────────────── */

/* **Why this driver polled, and why it need not.**
 *
 * A completion is a phase bit in a ring, so spinning on it is correct, and it
 * was the right first implementation. What it costs is not the spinning: one
 * hart is inside this kernel at a time, so a hart spinning on a completion is
 * a hart no other hart can replace, and the lock is held for the whole
 * transfer. On the fastest device on the board that is the longest the lock
 * is held by anything.
 *
 * **The polled path stays, and is reached every boot.** The admin queue
 * identifies the controller and creates the I/O queues during device
 * bring-up, before the interrupt controller exists, so the first commands
 * have no interrupt to wait for — and the root filesystem may be on this
 * disk, which is to say the kernel may be reading it before it can be told
 * about it.
 *
 * **The mask is the ordering trick.** A completion queue's interrupt is
 * requested when the queue is created, which happens long before a handler
 * exists; an interrupt nobody claims is one the PLIC re-raises for ever, and
 * then the machine does nothing else. So the controller's own mask
 * (`INTMS`) is set before any queue is created and cleared only once the
 * handler is installed — the same "mask last" rule the SD driver records,
 * enforced one level further out because here the device is configured
 * before the kernel is ready for it.
 */

/* Waits that ended in a timeout rather than an interrupt.
 *
 * Reported for the reason `irqwait.h` gives: a driver that has silently
 * fallen back to its timeout on every transfer is slower than the polling it
 * replaced and looks identical from outside. */
uint64_t nvme_interrupts_missed_count(void) {
    return nvme_interrupts_missed;
}

static int nvme_read(void *self, uint64_t lba, uint32_t count, void *buf);

/* Finds which word of the bridge's window a completion moves, and which bit.
 *
 * **The measurement this driver's one guess needs.** `ISTATUS_LOCAL 0x184`
 * and `INTA` at bit 24 are the PLDA offsets as Linux uses them for this IP;
 * with them the first interrupt-driven command hangs inside the trap
 * handler, which is what an uncleared latch looks like. Four register maps
 * in this kernel have been guessed wrong and every one was settled by
 * dumping the window in a single boot, so this does that: snapshot the
 * window, let the drive complete a command with its own interrupt
 * unmasked, snapshot again, and print what differs.
 *
 * Nothing is enabled at the interrupt controller, so a wrong guess costs a
 * boot's output rather than a hung board. The drive's own mask is opened
 * because a device that is not asserting cannot make the bridge latch
 * anything — that is the whole point of the exercise.
 */
/* Clears a pending bit latched before the kernel looked, the only way the
 * PLIC allows: enable, claim, complete, disable — with supervisor
 * interrupts held off throughout, so the enable cannot trap. Pending
 * afterwards means the line is **still asserted**, not merely stale. */
static void drain_a_stale_pending(uint32_t source) {
    uint64_t sstatus;
    uint32_t claimed;
    __asm__ volatile("csrrci %0, sstatus, 2" : "=r"(sstatus) : : "memory");
    plic_enable(source);
    claimed = plic_claim();
    if (claimed != 0) {
        plic_complete(claimed);
    }
    plic_disable(source);
    __asm__ volatile("csrs sstatus, %0" : : "r"(sstatus & 2u) : "memory");
    kprintf("nvme: claimed %u to drain it; PLIC %u pending now %u\n", claimed, source,
            plic_pending(source) ? 1u : 0u);
}

void nvme_measure_intx(const struct fdt *fdt, uint32_t mask, uint32_t source) {
    enum { FIRST = 0x100u / 4u, LAST = 0x200u / 4u };
    const volatile uint32_t *apb;
    uint64_t bytes = 0;
    uint32_t before[LAST - FIRST];
    uint8_t block[512];
    if (!nvme.up) {
        return;
    }
    apb = pci_bridge_apb(fdt, &bytes);
    if (apb == NULL || bytes < 0x200u) {
        kprintf("nvme: no apb window to measure\n");
        return;
    }
    /* **Cleared first**: INTA was already latched from before the kernel
     * looked (`01880000`), so a completion that set it again changed
     * nothing a before/after comparison could see. */
    write_reg(NVME_INTMS, 1u);
    if (mask != 0) {
        pci_bridge_apb_poke(fdt, 0x180u, mask); /* the mask under test */
    }
    pci_bridge_apb_poke(fdt, 0x184u, 0xffffffffu);
    plic_set_priority(source, 1u);
    kprintf("nvme: +180 %08x, +184 cleared with the drive masked: %08x; PLIC %u pending %u\n",
            apb[0x180u / 4u], apb[0x184u / 4u], source, plic_pending(source) ? 1u : 0u);
    drain_a_stale_pending(source);
    for (uint32_t i = 0; i < LAST - FIRST; i++) {
        before[i] = apb[FIRST + i];
    }
    write_reg(NVME_INTMC, 1u); /* let the drive assert; nothing listens */
    (void)nvme_read(NULL, 0, 1, block);
    for (uint32_t i = 0; i < LAST - FIRST; i++) {
        uint32_t now = apb[FIRST + i];
        if (now != before[i]) {
            kprintf("nvme: apb +%03x changed %08x -> %08x\n", (FIRST + i) * 4u, before[i], now);
        }
    }
    kprintf("nvme: apb +180 %08x +184 %08x after a completion; PLIC %u pending %u\n",
            apb[0x180u / 4u], apb[0x184u / 4u], source, plic_pending(source) ? 1u : 0u);
    /* **Does the latch answer to a write of 1s?** Nothing read can say, and
     * it is the question the hang turns on: if bit 24 clears and stays
     * clear, the offsets are right and the fault is re-assertion; if it
     * does not clear, the register or its semantics are wrong. The drive is
     * masked first so it cannot be re-asserting while this is tried. */
    write_reg(NVME_INTMS, 1u);
    pci_bridge_apb_poke(fdt, 0x184u, 0x0f000000u);
    kprintf("nvme: after writing 1s to +184 with the drive masked: %08x\n",
            apb[0x184u / 4u]);
    pci_bridge_apb_poke(fdt, 0x184u, 0xffffffffu);
    kprintf("nvme: after writing 1s to every bit of +184: %08x\n", apb[0x184u / 4u]);
    /* **Do bits 19 and 23 come back?** That is the question the hang turns
     * on now. If they re-assert on their own they are a live source, and
     * whether they can pull the line depends on the mask's polarity —
     * `+180` reads `ff77ffff`, which either enables everything but those
     * two or enables only those two, and the two readings demand opposite
     * writes. A source that re-asserts while enabled is a permanent
     * assertion, which is what arming the PLIC walks into. */
    for (uint32_t look = 0; look < 3u; look++) {
        kprintf("nvme: +184 a moment later: %08x\n", apb[0x184u / 4u]);
    }
}

int nvme_use_interrupts(const struct fdt *fdt) {
    const char *bridge = pci_bridge_path();
    uint32_t source;
    int rc;
    if (!nvme.up || nvme_irq_armed) {
        return nvme.up ? KERR_OK : KERR_NODEV;
    }
    if (bridge == NULL) {
        kprintf("nvme: no host bridge path; completions stay polled\n");
        return KERR_NOENT;
    }
    /* The bridge's line, not the device's: see `pci_bridge_path`. */
    source = fdt_get_u32(fdt, bridge, "interrupts", 0);
    if (source == 0u) {
        kprintf("nvme: no interrupt in the tree for %s; completions stay polled\n", bridge);
        return KERR_NOENT;
    }
    /* **The whole property, before trusting one cell of it.**
     *
     * Enabling a PLIC source that is already asserted — or that belongs to
     * something else — is a machine that takes one interrupt for ever, and
     * two boots were spent that way on the first cell of this property. A
     * PCIe bridge node commonly carries several interrupts (the legacy pins
     * and the MSI aggregate are not the same line), so the cells and the
     * names are reported and the choice is made from facts. This kernel has
     * paid for guessing a register map four times; a source number is the
     * same kind of guess. */
    {
        struct fdt_prop p;
        if (fdt_get_prop(fdt, bridge, "interrupts", &p) == KERR_OK) {
            kprintf("nvme: %s interrupts: %u bytes:", bridge, p.len);
            for (uint32_t i = 0; i + 3u < p.len && i < 64u; i += 4u) {
                uint32_t v = ((uint32_t)p.value[i] << 24) | ((uint32_t)p.value[i + 1] << 16) |
                             ((uint32_t)p.value[i + 2] << 8) | (uint32_t)p.value[i + 3];
                kprintf(" %u", v);
            }
            kprintf("\n");
        }
        if (fdt_get_prop(fdt, bridge, "interrupt-names", &p) == KERR_OK) {
            kprintf("nvme: names:");
            for (uint32_t i = 0; i < p.len && i < 96u; i++) {
                kprintf("%c", p.value[i] == 0 ? ' ' : (char)p.value[i]);
            }
            kprintf("\n");
        }
        /* **The bridge's register windows, by name.**
         *
         * Finishing this needs the controller's own interrupt status, which
         * is not in ECAM — it is in a second window the node names. Which
         * window, and what it is called, is a fact of this board rather
         * than of the IP, so it is read rather than assumed: four register
         * maps have been guessed wrong in this tree and each cost a boot.
         * The PLDA XpressRICH registers this needs (`IMASK_LOCAL 0x180`,
         * `ISTATUS_LOCAL 0x184`, INTA-INTD at bits 24-27) are offsets
         * *within* whichever of these is the bridge's control space. */
        if (fdt_get_prop(fdt, bridge, "reg-names", &p) == KERR_OK) {
            kprintf("nvme: reg-names:");
            for (uint32_t i = 0; i < p.len && i < 96u; i++) {
                kprintf("%c", p.value[i] == 0 ? ' ' : (char)p.value[i]);
            }
            kprintf("\n");
        }
        for (uint32_t which = 0; which < 4u; which++) {
            phys_t base = 0;
            uint64_t size = 0;
            if (fdt_device_reg(fdt, bridge, which, &base, &size) != KERR_OK) {
                break;
            }
            kprintf("nvme: reg[%u] %016llx + %llx\n", which, (unsigned long long)base,
                    (unsigned long long)size);
        }
        if (fdt_get_prop(fdt, bridge, "msi-parent", &p) == KERR_OK) {
            kprintf("nvme: the bridge has an msi-parent, so its pins may be MSI-routed\n");
        }
    }
    /* `minikern.nvmeirqprobe` reports and stops, which is how this number
     * gets read without risking the storm that reading it wrongly causes. */
    if (nvme_probe_only) {
        return KERR_NOENT;
    }
    /* **Said before it is acted on.** Unmasking a source nothing claims is a
     * machine that does nothing else, including printing, so the number this
     * is about to trust goes out while the console still works. The first
     * attempt hung here with nothing on the wire, which is what that costs. */
    kprintf("nvme: bridge %s says interrupt %u\n", bridge, source);
    /* **The demultiplexer before the handler**, because the handler clears
     * through it: armed the other way round, the first interrupt would be
     * acknowledged at the drive and left latched at the bridge. */
    rc = pci_bridge_intx_init(fdt);
    if (rc != KERR_OK) {
        kprintf("nvme: the bridge's INTx cannot be demultiplexed (rc %d); staying polled\n", rc);
        return rc;
    }
    /* **The number the handler needs, before the handler can run.**
     *
     * `irqwait_arm` installs the handler *and* enables the source, so
     * anything set afterwards is not set for the first interrupt — and this
     * handler masks `nvme_plic_source`, which would still be zero. That is
     * this file's own recorded rule, broken here: a port installed late is
     * a port that was not installed. It has cost this tree three bugs, and
     * reading the code for a different reason is how it was noticed. */
    nvme_plic_source = source;
    rc = irqwait_arm(&nvme_done, "nvme0_irq", source, quiet_the_pin);
    if (rc != KERR_OK) {
        kprintf("nvme: interrupt %u could not be armed (rc %d); completions stay polled\n",
                source, rc);
        return rc;
    }
    /* **Left masked.** `submit` unmasks before each command, so there is no
     * window here in which the controller can raise into a kernel that is
     * not yet waiting for it. */
    nvme_irq_armed = true;
    kprintf("nvme: completion interrupt %u armed; the lock is free while a command runs\n",
            source);
    return KERR_OK;
}

/* Waits for the controller's ready bit to reach `want`. */
static int wait_ready(bool want) {
    for (uint32_t spin = 0; spin < READY_SPINS; spin++) {
        uint32_t csts = read_reg(NVME_CSTS);
        if ((csts & CSTS_FATAL) != 0) {
            return KERR_IO;
        }
        if (((csts & CSTS_READY) != 0) == want) {
            return KERR_OK;
        }
    }
    return KERR_TIMEDOUT;
}

/* Identify: 4 KiB of description, either of the controller or of a
 * namespace. */
static int identify(uint32_t which, uint32_t nsid, void *buf) {
    struct nvme_command cmd = {0};
    cmd.opcode = ADMIN_IDENTIFY;
    cmd.namespace_id = nsid;
    /* **A bus address, because the controller does the reading.** */
    cmd.prp1 = (uint64_t)mmu_virt_to_phys(buf);
    cmd.cdw10 = which;
    return submit(&nvme.admin, &cmd, NULL);
}

/* The model string, which the controller reports space-padded rather than
 * terminated. */
static void take_model(const uint8_t *identify_page) {
    uint32_t end = 40u;
    for (uint32_t i = 0; i < 40u; i++) {
        nvme.model[i] = (char)identify_page[24u + i];
    }
    while (end > 0 && (nvme.model[end - 1u] == ' ' || nvme.model[end - 1u] == '\0')) {
        end--;
    }
    nvme.model[end] = '\0';
}

/* **The drive's own limit on one command** (MDTS), which this driver did
 * not read: it sent up to what its PRP list describes (2 MiB), and a 1 MiB
 * read failed on the board's drive. MDTS counts minimum pages as a power of
 * two; 0 means the drive sets no limit, and the list's 2 MiB remains. */
static void take_transfer_limit(uint8_t mdts) {
    uint64_t limit = MAX_TRANSFER_BYTES;
    if (mdts != 0u && mdts < 32u && (nvme.min_page << mdts) < limit) {
        limit = nvme.min_page << mdts;
    }
    nvme.max_transfer = limit;
    kprintf("nvme: at most %llu KiB a command (MDTS %u)\n", (unsigned long long)(limit / 1024u),
            mdts);
}

/* Whether the drive takes deallocate (TRIM) at all: the controller's
 * optional-command bits. A drive that lacks it answers the command with an
 * error, so it is never sent to one. */
static void take_capabilities(const uint8_t *identify_page) {
    uint16_t oncs = (uint16_t)(identify_page[IDENTIFY_ONCS] |
                               (identify_page[IDENTIFY_ONCS + 1u] << 8));
    nvme.can_deallocate = (oncs & ONCS_DSM) != 0;
    io_path.volatile_cache = nvme_identify_volatile_cache(identify_page);
    take_transfer_limit(identify_page[IDENTIFY_MDTS]);
}

/* Namespace 1's geometry: how many blocks, and how big each is. The size is
 * reported as a log2 in a table of formats, indexed by the format the
 * namespace is currently using. */
static void take_geometry(const uint8_t *ns_page) {
    uint64_t blocks = 0;
    uint32_t format_index, lbaf;
    for (uint32_t i = 0; i < 8u; i++) {
        blocks |= (uint64_t)ns_page[i] << (8u * i);
    }
    format_index = ns_page[26] & 0xfu;
    lbaf = (uint32_t)ns_page[128u + format_index * 4u + 2u];
    nvme.blocks = blocks;
    nvme.block_size = 1u << lbaf;
    nvme.dealloc_zeroes = (ns_page[IDENTIFY_DLFEAT] & 7u) == DLFEAT_READS_ZERO;
}

/* The I/O queue pair made known to the controller, over memory already
 * built: what a start does once, and a restart (`nvme_restart`) again. */
static int announce_io_queues(void) {
    struct nvme_command cmd = {0};
    int rc;
    /* The completion queue first: a submission queue names the completion
     * queue it reports into, so the order is not a preference. */
    cmd.opcode = ADMIN_CREATE_CQ;
    cmd.prp1 = nvme.io.cq_phys;
    cmd.cdw10 = (uint32_t)IO_QUEUE | ((QUEUE_ENTRIES - 1u) << 16);
    /* Bit 0 contiguous, bit 1 interrupts enabled, vector 0 in the high half.
     * **The interrupt is requested here although nothing can handle it yet**:
     * it is masked at the controller (below, before this runs) and unmasked
     * by `nvme_use_interrupts` once a handler exists. Asking for it later
     * would mean deleting and recreating a working queue. */
    cmd.cdw11 = 1u | 2u;
    rc = submit(&nvme.admin, &cmd, NULL);
    if (rc != KERR_OK) {
        return rc;
    }
    cmd = (struct nvme_command){0};
    cmd.opcode = ADMIN_CREATE_SQ;
    cmd.prp1 = nvme.io.sq_phys;
    cmd.cdw10 = (uint32_t)IO_QUEUE | ((QUEUE_ENTRIES - 1u) << 16);
    cmd.cdw11 = 1u | ((uint32_t)IO_QUEUE << 16); /* contiguous, reports into our CQ */
    return submit(&nvme.admin, &cmd, NULL);
}

static int create_io_queues(void) {
    int rc = build_queue(&nvme.io, IO_QUEUE);
    return rc != KERR_OK ? rc : announce_io_queues();
}

/* The list pages the controller reads during a transfer: a PRP list (more
 * than two pages of data) and a Dataset Management range. **Page-aligned
 * by construction** — a list that straddles a page is one whose far half
 * the controller cannot reach — and written only by `nvme_io`'s lock
 * holder, because the controller reads them while the command runs. */
static uint64_t prp_list[NVME_PRP_ENTRIES] __attribute__((aligned(4096)));
static struct nvme_dsm_range dsm_ranges[NVME_PAGE_BYTES / sizeof(struct nvme_dsm_range)]
    __attribute__((aligned(4096)));

/* The device, one command at a time (nvme_io.h says why). */
static struct irqwait_device nvme_device;

static int io_submit(void *self, const struct nvme_command *cmd) {
    (void)self;
    return submit(&nvme.io, cmd, NULL);
}

/* A bus address, because the controller does the reading. */
static uint64_t io_bus(void *self, const void *p) {
    (void)self;
    return (uint64_t)mmu_virt_to_phys(p);
}

/* The I/O command path; its geometry and cache flag are filled in by
 * identify, before `nvme.up`. */
static struct nvme_io io_path = {
    .queue = {.submit = io_submit, .bus = io_bus, .self = NULL},
    .prp_list = prp_list,
    .ranges = dsm_ranges,
};

static uint8_t health_page[NVME_PAGE_BYTES] __attribute__((aligned(4096)));

uint32_t nvme_temperatures(int32_t mdeg[NVME_TEMPERATURES]) {
    struct nvme_command cmd = {0};
    int rc;
    if (!nvme.up) {
        return 0;
    }
    cmd.opcode = ADMIN_GET_LOG_PAGE;
    cmd.namespace_id = 0xffffffffu; /* the controller's, not one namespace's */
    cmd.prp1 = (uint64_t)mmu_virt_to_phys(health_page);
    cmd.cdw10 = LOG_HEALTH | ((NVME_HEALTH_BYTES / 4u - 1u) << 16); /* its length in words, zero-based */
    exclusion_take(&io_path.lock); /* one command in flight, the admin queue's included */
    rc = submit(&nvme.admin, &cmd, NULL);
    rc = rc == KERR_OK ? (int)nvme_health_temperatures(health_page, mdeg) : 0;
    exclusion_give(&io_path.lock);
    return (uint32_t)rc;
}

static int nvme_read(void *self, uint64_t lba, uint32_t count, void *buf) {
    (void)self;
    if (!nvme.up || count == 0 || lba + count > nvme.blocks) {
        return KERR_INVAL;
    }
    return nvme_io_transfer(&io_path, NVME_IO_READ, lba, count, buf);
}

static int nvme_write(void *self, uint64_t lba, uint32_t count, const void *buf) {
    (void)self;
    if (!nvme.up || count == 0 || lba + count > nvme.blocks) {
        return KERR_INVAL;
    }
    return nvme_io_transfer(&io_path, NVME_IO_WRITE, lba, count, (void *)(uintptr_t)buf);
}

/* **Durable, not merely written.** A drive whose Identify says it has a
 * volatile write cache (VWC) acknowledges a write when the data is in that
 * cache, so the filesystem's write-ahead order — log, device flush, then
 * the blocks it describes (`xfs_log_checkpoint`) — holds across a power cut
 * only if this sends a Flush. It was a no-op until 2026-12-14. */
static int nvme_flush(void *self) {
    (void)self;
    return nvme.up ? nvme_io_flush(&io_path) : KERR_NODEV;
}

uint64_t nvme_flush_count(void) {
    return io_path.flushes;
}

static int nvme_discard(void *self, uint64_t lba, uint32_t count) {
    (void)self;
    if (!nvme.up || !nvme.can_deallocate || count == 0 || lba + count > nvme.blocks) {
        return KERR_INVAL;
    }
    return nvme_io_deallocate(&io_path, lba, count);
}

/* The I/O path, once identify has said what the drive is: its geometry,
 * and the device lock every command holds (nvme_io.h). Said in the log,
 * because whether a flush reaches the drive is otherwise invisible. */
static void start_the_io_path(void) {
    io_path.block_size = nvme.block_size;
    io_path.max_transfer = nvme.max_transfer;
    io_path.lock = irqwait_device_port(&nvme_device);
    kprintf("nvme: %s\n", io_path.volatile_cache
                              ? "volatile write cache present: a flush sends Flush"
                              : "no volatile write cache: a completed write is durable");
}

/* What the drive said about TRIM, in the boot log: whether a filesystem's
 * trim will reach it is otherwise invisible. */
static void say_deallocate(void) {
    if (!nvme.can_deallocate) {
        kprintf("nvme: deallocate not supported\n");
        return;
    }
    kprintf("nvme: deallocate supported, a deallocated block reads back %s\n",
            nvme.dealloc_zeroes ? "as zeroes" : "undefined");
}

static int enable_with_the_admin_queue(void);

/* A queue as new, over its own pages: empty rings, the first phase. */
static void reset_queue(struct nvme_queue *q) {
    for (uint32_t i = 0; i < 4096u; i++) {
        ((volatile uint8_t *)q->sq)[i] = 0;
        ((volatile uint8_t *)q->cq)[i] = 0;
    }
    q->sq_tail = 0;
    q->cq_head = 0;
    q->phase = true;
}

int nvme_restart(void) {
    int rc;
    if (nvme.regs == NULL || nvme.admin.sq == NULL || nvme.io.sq == NULL) {
        return KERR_NODEV;
    }
    reset_queue(&nvme.admin);
    reset_queue(&nvme.io);
    write_reg(NVME_INTMS, 0xffffffffu);
    write_reg(NVME_CC, 0);
    rc = wait_ready(false);
    rc = rc != KERR_OK ? rc : enable_with_the_admin_queue();
    rc = rc != KERR_OK ? rc : announce_io_queues();
    nvme.up = rc == KERR_OK;
    return rc;
}

void nvme_quiesce(void) {
    if (!nvme.up) {
        return;
    }
    write_reg(NVME_INTMS, 0xffffffffu);
    write_reg(NVME_CC, 0);
    (void)wait_ready(false);
    nvme.up = false;
}

bool nvme_can_deallocate(void) {
    return nvme.up && nvme.can_deallocate;
}

bool nvme_deallocated_reads_zero(void) {
    return nvme.dealloc_zeroes;
}

/* The admin queue's size and addresses given, and the controller enabled. */
static int enable_with_the_admin_queue(void) {
    write_reg(NVME_AQA, (QUEUE_ENTRIES - 1u) | ((QUEUE_ENTRIES - 1u) << 16));
    write_reg64(NVME_ASQ, nvme.admin.sq_phys);
    write_reg64(NVME_ACQ, nvme.admin.cq_phys);
    write_reg(NVME_CC, CC_ENABLE | (6u << CC_IOSQES_SHIFT) | (4u << CC_IOCQES_SHIFT));
    return wait_ready(true);
}

/* Brings the controller up: reset, admin queues, enable, identify. */
static int start_controller(void) {
    uint64_t cap = (uint64_t)read_reg(NVME_CAP) | ((uint64_t)read_reg(NVME_CAP + 4u) << 32);
    int rc;
    nvme.doorbell_stride = 4u << ((cap >> 32) & 0xfu);
    nvme.min_page = 4096ull << ((cap >> 48) & 0xfu);
    /* **Masked before anything can raise.** The queues below ask for
     * completion interrupts, and the handler for them is installed much
     * later — the interrupt controller does not exist during device
     * bring-up. An unclaimed interrupt is one the PLIC re-raises for ever,
     * which is a machine that does nothing else, so the window between
     * "the queue will raise" and "something will answer" is closed here
     * rather than hoped about. `0xffffffff` masks all 32 vectors; only
     * vector 0 is ever used, and masking the rest costs one store. */
    write_reg(NVME_INTMS, 0xffffffffu);
    write_reg(NVME_CC, 0); /* disable before touching the admin queue addresses */
    rc = wait_ready(false);
    rc = rc != KERR_OK ? rc : build_queue(&nvme.admin, ADMIN_QUEUE);
    return rc != KERR_OK ? rc : enable_with_the_admin_queue();
}

/* The buffer an identify command writes into.
 *
 * **Page-aligned by construction, not by allocation.** A command's data
 * pointer is a PRP entry: a page address plus an offset, and identify
 * requires that offset to be zero. The heap returns 8-byte-aligned memory,
 * so a `kzalloc(4096)` here gave the controller a pointer into the middle of
 * a page and the command came back with an error — on real silicon. QEMU's
 * model accepts it, which is why the queues were allocated as pages and this
 * one buffer was not: the mistake was invisible for as long as there was no
 * drive to refuse it.
 *
 * Static rather than allocated because it is used twice during start-up and
 * never afterwards, and because an alignment that the type system states is
 * one a later edit cannot quietly lose. */
static uint8_t identify_buffer[4096] __attribute__((aligned(4096)));

/* What the drive is — model, optional commands, namespace 1's geometry —
 * and then the I/O queues it will be used through. */
static int identify_drive(uint8_t *page) {
    int rc;
    for (uint32_t i = 0; i < sizeof identify_buffer; i++) {
        identify_buffer[i] = 0;
    }
    rc = identify(1u, 0, page); /* the controller */
    if (rc == KERR_OK) {
        take_model(page);
        take_capabilities(page);
        rc = identify(0u, 1u, page); /* namespace 1 */
    }
    if (rc == KERR_OK) {
        take_geometry(page);
        rc = create_io_queues();
    }
    return rc;
}

/* The link the drive trained to: the ceiling any throughput is judged by. */
static void report_the_link(void) {
    struct pci_link l;
    if (pci_link_status(&nvme.pci, &l) != KERR_OK) {
        kprintf("nvme: no PCI Express capability to read the link from\n");
        return;
    }
    kprintf("nvme: PCIe link gen%u x%u (the drive can do gen%u x%u), payload %u B, read request %u B\n",
            l.speed, l.width, l.max_speed, l.max_width, l.payload, l.read_request);
}

int nvme_init(struct blockdev *out) {
    uint8_t *page = identify_buffer;
    int rc = pci_find_class(NVME_PCI_CLASS, NVME_PCI_CLASS_MASK, &nvme.pci);
    if (rc != KERR_OK) {
        return rc;
    }
    /* The mapped address, not the bus address: `bar0` is what the device
     * decodes and `bar0_virt` is what this kernel can load from. */
    nvme.regs = (volatile uint32_t *)nvme.pci.bar0_virt;
    /* The controller's capability register, before anything is asked of it.
     * A drive that is mapped but not reachable reads all-ones or zeros here,
     * which separates "the bridge does not forward this address" from "the
     * controller refused to start" — two failures that otherwise look the
     * same from outside. */
    report_the_link();
    kprintf("nvme: bar0 %016llx, cap %08x%08x\n", (unsigned long long)nvme.pci.bar0,
            (unsigned)nvme.regs[1], (unsigned)nvme.regs[0]);
    rc = start_controller();
    if (rc != KERR_OK) {
        kprintf("nvme: the controller would not start (rc %d)\n", rc);
        return rc;
    }
    rc = identify_drive(page);
    if (rc != KERR_OK) {
        kprintf("nvme: identify or queue setup failed (rc %d)\n", rc);
        return rc;
    }
    start_the_io_path();
    nvme.up = true;
    say_deallocate();
    *out = (struct blockdev){.read = nvme_read, .write = nvme_write, .flush = nvme_flush,
                             .discard = nvme.can_deallocate ? nvme_discard : NULL,
                             .self = NULL, .block_size = nvme.block_size, .blocks = nvme.blocks,
                             .read_only = false, .discard_zeroes = nvme.dealloc_zeroes};
    return KERR_OK;
}

const char *nvme_model(void) {
    return nvme.up ? nvme.model : "";
}

uint64_t nvme_blocks(void) {
    return nvme.blocks;
}

uint32_t nvme_block_size(void) {
    return nvme.block_size;
}
