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

#define PCM_OUTPUTS 4u /* the jack and three USB sound devices */
#define PCM_DEVICES (2u * PCM_OUTPUTS) /* and as many that record */ /* the jack, and a USB sound device */

/* An output. Everything here is touched under the kernel lock: the
 * syscalls, and the interrupt, which is not lockless. `seen` is what the last
 * read returned, for the holder, of whom there is one. */
static struct pcm_device {
    struct pcm_port port;
    struct pcm_setup setup;
    struct dma_mem list;   /* the controller's, never mapped */
    struct dma_mem buffer; /* the ring, mapped by the holder */
    struct file *holder;
    uint64_t played, seen, interrupts;
    bool running, failed, up;
    bool stuck; /* a stop that did not stop: its memory is never given back or used again */
    char path[16];
} devices[PCM_DEVICES];

/* What the hardware played since the last look, counted; a holder blocked in
 * read is told. */
static void serve(struct pcm_device *d) {
    uint32_t done = 0;
    if (!d->running || d->failed) {
        return;
    }
    if (d->port.serve(d->port.self, &done) != KERR_OK) {
        d->failed = true;
    }
    d->played += done;
    if ((done != 0 || d->failed) && d->holder != NULL) {
        chardev_wake(d->holder);
    }
}

static void on_interrupt(void *self) {
    struct pcm_device *d = self;
    d->interrupts++;
    serve(d);
}

static uint64_t period_ns(struct pcm_device *d) {
    return (uint64_t)d->setup.period_frames * 1000000000ull / d->setup.rate;
}

/* Silence into the ring, so what still plays is nothing. */
static void silence_the_ring(struct pcm_device *d) {
    uint32_t *words = d->buffer.cpu;
    for (uint64_t i = 0; i < d->buffer.bytes / sizeof *words; i++) {
        words[i] = 0;
    }
    dma_publish();
}

/* The device told to end, and slept on until it has: the ring once round at
 * most, and the kernel lock is let go meanwhile. */
static void let_it_play_out(struct pcm_device *d) {
    const uint64_t until = timer_ns() + (d->setup.periods + 1u) * period_ns(d);
    silence_the_ring(d);
    d->port.wind_down(d->port.self);
    while (d->port.still_playing(d->port.self) && timer_ns() < until) {
        (void)sched_sleep_until(timer_ns() + WIND_DOWN_STEP_NS);
    }
}

static void stop(struct pcm_device *d) {
    if (d->running) {
        let_it_play_out(d);
        d->stuck = d->port.stop(d->port.self) != KERR_OK;
        d->running = false;
    }
}

/* The memory goes back; a mapping of the ring keeps its area until unmapped.
 * **Not when the device did not stop**: a controller still following the list
 * would write into whatever the memory became, so it is kept, forgotten. */
static void let_go_of_the_ring(struct pcm_device *d) {
    stop(d);
    if (d->stuck) {
        d->list = d->buffer = (struct dma_mem){0};
    }
    dma_free(&d->list);
    dma_free(&d->buffer);
    d->setup = (struct pcm_setup){0};
}

static int32_t pcm_open(struct file *f) {
    struct pcm_device *d = f->priv;
    if (d->holder != NULL) {
        return KERR_BUSY;
    }
    d->holder = f;
    d->played = d->seen = d->interrupts = 0;
    d->failed = false;
    return KERR_OK;
}

static void pcm_release(struct file *f) {
    struct pcm_device *d = f->priv;
    if (d->holder == f) {
        let_go_of_the_ring(d);
        d->holder = NULL;
    }
}

static bool setup_makes_sense(const struct pcm_device *d, const struct pcm_setup *s) {
    return pcmcheck_shape_fits(s->period_frames, s->periods) && d->port.takes_rate(d->port.self, s->rate);
}

/* The list's memory and the ring's, both zeroed: silence until written. */
static int make_the_ring(struct pcm_device *d, const struct pcm_setup *s) {
    const struct dma_request list = {.name = "pcm_list", .bytes = s->periods * LIST_ITEM_BYTES,
                                     .one_run = true, .snoops = true};
    const struct dma_request ring = {.name = "pcm_ring",
                                     .bytes = pcmcheck_ring_bytes(s->period_frames, s->periods),
                                     .one_run = true, .snoops = true};
    int rc = dma_alloc(&list, &d->list);
    rc = rc != KERR_OK ? rc : dma_alloc(&ring, &d->buffer);
    if (rc != KERR_OK) {
        let_go_of_the_ring(d);
    }
    return rc;
}

static int32_t set_up(struct pcm_device *d, virt_t arg) {
    struct pcm_setup s;
    int rc;
    if (uspace_copy_in(&s, arg, sizeof s) != KERR_OK) {
        return KERR_FAULT;
    }
    if (d->running) {
        return KERR_BUSY;
    }
    if (d->stuck) {
        return KERR_IO;
    }
    if (!setup_makes_sense(d, &s)) {
        return KERR_INVAL;
    }
    let_go_of_the_ring(d);
    s.frame_bytes = PCMCHECK_FRAME_BYTES;
    rc = make_the_ring(d, &s);
    if (rc != KERR_OK) {
        return rc;
    }
    d->setup = s;
    return uspace_copy_out(arg, &s, sizeof s);
}

static int32_t start(struct pcm_device *d) {
    const struct pcm_ring ring = {
        .items = d->list.cpu,
        .items_at = dma_address(&d->list, 0),
        .items_bytes = d->setup.periods * LIST_ITEM_BYTES,
        .buffer_at = dma_address(&d->buffer, 0),
        .periods = d->setup.periods,
        .period_bytes = d->setup.period_frames * PCMCHECK_FRAME_BYTES,
    };
    int rc;
    if (d->setup.periods == 0) {
        return KERR_INVAL;
    }
    if (d->running) {
        return KERR_BUSY;
    }
    dma_publish(); /* what the holder wrote into the ring, before it is read */
    rc = d->port.start(d->port.self, d->setup.rate, &ring);
    d->running = rc == KERR_OK;
    d->failed = false;
    return rc;
}

static uint32_t state_now(struct pcm_device *d) {
    return (d->setup.periods != 0 ? PCM_STATE_SET_UP : 0u) |
           (d->running ? PCM_STATE_RUNNING : 0u) | (d->failed ? PCM_STATE_FAILED : 0u);
}

static int32_t status(struct pcm_device *d, virt_t arg) {
    struct pcm_status st = {0};
    serve(d);
    st.periods_played = d->played;
    st.offset_bytes = d->running ? d->port.offset(d->port.self) : 0;
    st.state = state_now(d);
    st.interrupts = d->interrupts;
    return uspace_copy_out(arg, &st, sizeof st);
}

static int32_t pcm_ioctl(struct file *f, uint32_t request, virt_t arg) {
    struct pcm_device *d = f->priv;
    switch (request) {
    case PCM_SETUP:
        return set_up(d, arg);
    case PCM_START:
        return start(d);
    case PCM_STOP:
        stop(d);
        return d->stuck ? KERR_IO : KERR_OK;
    case PCM_STATUS:
        return status(d, arg);
    default:
        return KERR_NOTTY;
    }
}

/* Blocks (KERR_AGAIN, which the read path sleeps on) until a period more was
 * played than this holder last read; then that count, 8 bytes. */
static int32_t pcm_read(struct file *f, void *buf, uint32_t n) {
    struct pcm_device *d = f->priv;
    if (n < sizeof d->played) {
        return KERR_INVAL;
    }
    serve(d);
    if (d->failed) {
        return KERR_IO;
    }
    if (!d->running || d->played == d->seen) {
        return d->running ? KERR_AGAIN : KERR_INVAL;
    }
    if (uspace_copy_out((virt_t)(uintptr_t)buf, &d->played, sizeof d->played) != KERR_OK) {
        return KERR_FAULT;
    }
    d->seen = d->played;
    return (int32_t)sizeof d->played;
}

static uint32_t pcm_poll(struct file *f) {
    struct pcm_device *d = f->priv;
    serve(d);
    return (d->failed ? EPOLLERR : 0u) | (d->played != d->seen ? EPOLLIN : 0u);
}

static struct area *pcm_map_area(struct file *f, uint64_t offset, uint64_t *inside) {
    struct pcm_device *d = f->priv;
    if (d->buffer.area == NULL || !pcmcheck_offset_in_ring(offset, d->buffer.bytes)) {
        return NULL;
    }
    *inside = offset;
    return d->buffer.area;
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
    static struct irq_handler handler[PCM_DEVICES];
    uint32_t index = number + (port->capture ? PCM_OUTPUTS : 0u);
    struct pcm_device *d = number < PCM_OUTPUTS ? &devices[index] : NULL;
    struct chardev c = {.ops = &pcm_ops, .owner = {.mode = 0600u}, .major = 240u, .minor = 16u + index, .priv = d};
    int rc;
    if (d == NULL || d->up) {
        return d == NULL ? KERR_INVAL : KERR_BUSY;
    }
    d->port = *port;
    (void)kfmt_snprintf(d->path, sizeof d->path, port->capture ? "/dev/mic%u" : "/dev/pcm%u", number);
    c.path = d->path;
    rc = chardev_register(&c);
    if (rc == KERR_OK && port->interrupt != 0) {
        handler[index] = (struct irq_handler){.handle = on_interrupt, .self = d, .name = "pcm_dma"};
        rc = irq_register(port->interrupt, &handler[index]);
    }
    d->up = rc == KERR_OK;
    return rc;
}
