#include "kernel/pcmdev.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "core/pcmcheck.h"
#include "kernel/chardev.h"
#include "kernel/dmamem.h"
#include "kernel/file.h"
#include "kernel/irq.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

#define LIST_ITEM_BYTES 64u /* the DMA controller's list item */
#define WIND_DOWN_STEP_NS 1000000ull

/* The one output. Everything here is touched under the kernel lock: the
 * syscalls, and the interrupt, which is not lockless. `seen` is what the last
 * read returned, for the holder, of whom there is one. */
static struct {
    struct pcm_port port;
    struct pcm_setup setup;
    struct dma_mem list;   /* the controller's, never mapped */
    struct dma_mem buffer; /* the ring, mapped by the holder */
    struct file *holder;
    uint64_t played, seen, interrupts;
    bool running, failed, up;
    bool stuck; /* a stop that did not stop: its memory is never given back or used again */
    char path[16];
} pcm;

/* What the hardware played since the last look, counted; a holder blocked in
 * read is told. */
static void serve(void) {
    uint32_t done = 0;
    if (!pcm.running || pcm.failed) {
        return;
    }
    if (pcm.port.serve(pcm.port.self, &done) != KERR_OK) {
        pcm.failed = true;
    }
    pcm.played += done;
    if ((done != 0 || pcm.failed) && pcm.holder != NULL) {
        chardev_wake(pcm.holder);
    }
}

static void on_interrupt(void *self) {
    (void)self;
    pcm.interrupts++;
    serve();
}

static uint64_t period_ns(void) {
    return (uint64_t)pcm.setup.period_frames * 1000000000ull / pcm.setup.rate;
}

/* Silence into the ring, so what still plays is nothing. */
static void silence_the_ring(void) {
    uint32_t *words = pcm.buffer.cpu;
    for (uint64_t i = 0; i < pcm.buffer.bytes / sizeof *words; i++) {
        words[i] = 0;
    }
    dma_publish();
}

/* The device told to end, and slept on until it has: the ring once round at
 * most, and the kernel lock is let go meanwhile. */
static void let_it_play_out(void) {
    const uint64_t until = timer_ns() + (pcm.setup.periods + 1u) * period_ns();
    silence_the_ring();
    pcm.port.wind_down(pcm.port.self);
    while (pcm.port.still_playing(pcm.port.self) && timer_ns() < until) {
        (void)sched_sleep_until(timer_ns() + WIND_DOWN_STEP_NS);
    }
}

static void stop(void) {
    if (pcm.running) {
        let_it_play_out();
        pcm.stuck = pcm.port.stop(pcm.port.self) != KERR_OK;
        pcm.running = false;
    }
}

/* The memory goes back; a mapping of the ring keeps its area until unmapped.
 * **Not when the device did not stop**: a controller still following the list
 * would write into whatever the memory became, so it is kept, forgotten. */
static void let_go_of_the_ring(void) {
    stop();
    if (pcm.stuck) {
        pcm.list = pcm.buffer = (struct dma_mem){0};
    }
    dma_free(&pcm.list);
    dma_free(&pcm.buffer);
    pcm.setup = (struct pcm_setup){0};
}

static int32_t pcm_open(struct file *f) {
    if (pcm.holder != NULL) {
        return KERR_BUSY;
    }
    pcm.holder = f;
    pcm.played = pcm.seen = pcm.interrupts = 0;
    pcm.failed = false;
    return KERR_OK;
}

static void pcm_release(struct file *f) {
    if (pcm.holder == f) {
        let_go_of_the_ring();
        pcm.holder = NULL;
    }
}

static bool setup_makes_sense(const struct pcm_setup *s) {
    return pcmcheck_shape_fits(s->period_frames, s->periods) && pcm.port.takes_rate(pcm.port.self, s->rate);
}

/* The list's memory and the ring's, both zeroed: silence until written. */
static int make_the_ring(const struct pcm_setup *s) {
    const struct dma_request list = {.name = "pcm_list", .bytes = s->periods * LIST_ITEM_BYTES,
                                     .one_run = true, .snoops = true};
    const struct dma_request ring = {.name = "pcm_ring",
                                     .bytes = pcmcheck_ring_bytes(s->period_frames, s->periods),
                                     .one_run = true, .snoops = true};
    int rc = dma_alloc(&list, &pcm.list);
    rc = rc != KERR_OK ? rc : dma_alloc(&ring, &pcm.buffer);
    if (rc != KERR_OK) {
        let_go_of_the_ring();
    }
    return rc;
}

static int32_t set_up(virt_t arg) {
    struct pcm_setup s;
    int rc;
    if (uspace_copy_in(&s, arg, sizeof s) != KERR_OK) {
        return KERR_FAULT;
    }
    if (pcm.running) {
        return KERR_BUSY;
    }
    if (pcm.stuck) {
        return KERR_IO;
    }
    if (!setup_makes_sense(&s)) {
        return KERR_INVAL;
    }
    let_go_of_the_ring();
    s.frame_bytes = PCMCHECK_FRAME_BYTES;
    rc = make_the_ring(&s);
    if (rc != KERR_OK) {
        return rc;
    }
    pcm.setup = s;
    return uspace_copy_out(arg, &s, sizeof s);
}

static int32_t start(void) {
    const struct pcm_ring ring = {
        .items = pcm.list.cpu,
        .items_at = dma_address(&pcm.list, 0),
        .items_bytes = pcm.setup.periods * LIST_ITEM_BYTES,
        .buffer_at = dma_address(&pcm.buffer, 0),
        .periods = pcm.setup.periods,
        .period_bytes = pcm.setup.period_frames * PCMCHECK_FRAME_BYTES,
    };
    int rc;
    if (pcm.setup.periods == 0) {
        return KERR_INVAL;
    }
    if (pcm.running) {
        return KERR_BUSY;
    }
    dma_publish(); /* what the holder wrote into the ring, before it is read */
    rc = pcm.port.start(pcm.port.self, pcm.setup.rate, &ring);
    pcm.running = rc == KERR_OK;
    pcm.failed = false;
    return rc;
}

static uint32_t state_now(void) {
    return (pcm.setup.periods != 0 ? PCM_STATE_SET_UP : 0u) |
           (pcm.running ? PCM_STATE_RUNNING : 0u) | (pcm.failed ? PCM_STATE_FAILED : 0u);
}

static int32_t status(virt_t arg) {
    struct pcm_status st = {0};
    serve();
    st.periods_played = pcm.played;
    st.offset_bytes = pcm.running ? pcm.port.offset(pcm.port.self) : 0;
    st.state = state_now();
    st.interrupts = pcm.interrupts;
    return uspace_copy_out(arg, &st, sizeof st);
}

static int32_t pcm_ioctl(struct file *f, uint32_t request, virt_t arg) {
    (void)f;
    switch (request) {
    case PCM_SETUP:
        return set_up(arg);
    case PCM_START:
        return start();
    case PCM_STOP:
        stop();
        return pcm.stuck ? KERR_IO : KERR_OK;
    case PCM_STATUS:
        return status(arg);
    default:
        return KERR_NOTTY;
    }
}

/* Blocks (KERR_AGAIN, which the read path sleeps on) until a period more was
 * played than this holder last read; then that count, 8 bytes. */
static int32_t pcm_read(struct file *f, void *buf, uint32_t n) {
    (void)f;
    if (n < sizeof pcm.played) {
        return KERR_INVAL;
    }
    serve();
    if (pcm.failed) {
        return KERR_IO;
    }
    if (!pcm.running || pcm.played == pcm.seen) {
        return pcm.running ? KERR_AGAIN : KERR_INVAL;
    }
    if (uspace_copy_out((virt_t)(uintptr_t)buf, &pcm.played, sizeof pcm.played) != KERR_OK) {
        return KERR_FAULT;
    }
    pcm.seen = pcm.played;
    return (int32_t)sizeof pcm.played;
}

static uint32_t pcm_poll(struct file *f) {
    (void)f;
    serve();
    return (pcm.failed ? EPOLLERR : 0u) | (pcm.played != pcm.seen ? EPOLLIN : 0u);
}

static struct area *pcm_map_area(struct file *f, uint64_t offset, uint64_t *inside) {
    (void)f;
    if (pcm.buffer.area == NULL || !pcmcheck_offset_in_ring(offset, pcm.buffer.bytes)) {
        return NULL;
    }
    *inside = offset;
    return pcm.buffer.area;
}

static int32_t pcm_map_page(struct file *f, uint64_t offset, phys_t *phys) {
    (void)f;
    (void)offset;
    (void)phys;
    return KERR_INVAL; /* only the ring, which is an area */
}

static const struct file_ops pcm_ops = {
    .read = pcm_read,
    .poll = pcm_poll,
    .release = pcm_release,
    .ioctl = pcm_ioctl,
    .map_page = pcm_map_page,
    .map_area = pcm_map_area,
    .open = pcm_open,
};

int pcmdev_install(uint32_t number, const struct pcm_port *port) {
    static const struct irq_handler handler = {.handle = on_interrupt, .name = "pcm_dma"};
    struct chardev d = {.ops = &pcm_ops, .owner = {.mode = 0600u}, .major = 240u, .minor = 16u};
    int rc;
    if (pcm.up) {
        return KERR_BUSY;
    }
    pcm.port = *port;
    (void)kfmt_snprintf(pcm.path, sizeof pcm.path, "/dev/pcm%u", number);
    d.path = pcm.path;
    d.minor += number;
    rc = chardev_register(&d);
    if (rc == KERR_OK && port->interrupt != 0) {
        rc = irq_register(port->interrupt, &handler);
    }
    pcm.up = rc == KERR_OK;
    return rc;
}
