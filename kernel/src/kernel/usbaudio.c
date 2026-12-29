#include "kernel/usbaudio.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/usbaudio.h"
#include "core/usbdesc.h"
#include "drivers/xhci.h"
#include "kernel/mem.h"
#include "kernel/pcmdev.h"
#include "kernel/sched.h"
#include "lib/kfmt.h"

#define CONFIG_ROOM 1024u
#define SLOTS 16u          /* packet buffers, in one page */
#define SLOT_BYTES 256u    /* 64 frames of stereo: more than a millisecond at 48 kHz */
#define AHEAD 8u           /* packets kept queued: eight milliseconds of sound */
#define FEED_NS 2000000ull /* how often the thread looks */
#define USB_SET_CONFIGURATION 9u
#define USB_SET_INTERFACE 11u
#define PCM_NUMBER 1u

static struct {
    bool known;    /* /dev/pcm1 is installed, and the thread runs */
    bool there;    /* a device is plugged in */
    uint32_t device;
    struct usbaudio_stream stream;
    int pipe;      /* the isochronous endpoint while playing; -1 otherwise */
    bool playing, feeding;
    uint32_t rate, carry;
    const uint8_t *ring; /* the server's ring, and its shape */
    uint32_t ring_bytes, period_bytes;
    uint32_t read_at;    /* where in the ring the next packet is taken from */
    uint8_t *packets;    /* SLOTS buffers of SLOT_BYTES */
    phys_t packets_phys;
    uint16_t size[SLOTS]; /* the bytes of each packet queued, by slot */
    uint32_t next, oldest, in_flight;
    uint64_t sent_bytes, periods_told;
    uint64_t starts, packets_sent;
} a = {.pipe = -1};

/* ── the feeding ───────────────────────────────────────────────────────── */

/* One packet filled from the ring and queued: a millisecond of frames. */
static bool queue_a_packet(void) {
    uint32_t slot = a.next % SLOTS, bytes = usbaudio_packet_frames(a.rate, &a.carry) * 4u;
    uint8_t *to = a.packets + slot * SLOT_BYTES;
    bytes = bytes > SLOT_BYTES ? SLOT_BYTES : bytes;
    for (uint32_t i = 0; i < bytes; i++) {
        to[i] = a.feeding ? a.ring[(a.read_at + i) % a.ring_bytes] : 0u;
    }
    if (xhci_isoch_queue(a.pipe, a.packets_phys + slot * SLOT_BYTES, bytes) != KERR_OK) {
        return false;
    }
    a.size[slot] = (uint16_t)bytes;
    a.read_at = (a.read_at + bytes) % a.ring_bytes;
    a.next++;
    a.in_flight++;
    return true;
}

/* What the controller has finished with counted, and the queue filled again. */
static void feed(void) {
    for (uint32_t done = xhci_isoch_done(a.pipe); done != 0 && a.in_flight != 0; done--) {
        a.sent_bytes += a.size[a.oldest % SLOTS];
        a.oldest++;
        a.in_flight--;
        a.packets_sent++;
    }
    while (a.feeding && a.in_flight < AHEAD && queue_a_packet()) {
    }
}

/* The usbaudio thread: every two milliseconds, while something plays. Ends never. */
static void keep_feeding(void *arg) {
    (void)arg;
    for (;;) {
        (void)sched_sleep_until(timer_ns() + FEED_NS);
        if (a.playing && a.there) {
            feed();
        }
    }
}

/* ── the sound server's port ───────────────────────────────────────────── */

static bool takes_rate(void *self, uint32_t rate) {
    uint32_t largest = (rate + 999u) / 1000u * 4u; /* the most bytes one millisecond takes */
    (void)self;
    return a.there && usbaudio_takes(&a.stream, rate) && largest <= SLOT_BYTES && largest <= a.stream.max_packet;
}

/* The stream's setting selected (0: none, which silences the endpoint). */
static int select_setting(uint8_t setting) {
    struct xhci_setup set = {0x01u, USB_SET_INTERFACE, setting, a.stream.interface, 0};
    return xhci_control(a.device, &set, NULL);
}

static int set_the_rate(uint32_t rate) {
    struct usbaudio_request r = usbaudio_set_rate(a.stream.endpoint, rate);
    struct xhci_setup set = {r.type, r.request, r.value, r.index, r.length};
    return a.stream.rate_is_set ? xhci_control(a.device, &set, r.data) : KERR_OK;
}

/* The stream's isochronous endpoint made ready at the device's speed. */
static int open_the_endpoint(void) {
    struct xhci_device info;
    int rc = xhci_device_info(a.device, &info);
    return rc != KERR_OK ? rc
                         : xhci_isoch_open(a.device, a.stream.endpoint, a.stream.max_packet,
                                           usbdesc_xhci_interval(info.speed, a.stream.b_interval));
}

static int start(void *self, uint32_t rate, const struct pcm_ring *ring) {
    int rc;
    (void)self;
    if (!a.there) {
        return KERR_NODEV;
    }
    a.pipe = open_the_endpoint();
    rc = a.pipe < 0 ? a.pipe : select_setting(a.stream.setting);
    rc = rc != KERR_OK ? rc : set_the_rate(rate);
    if (rc != KERR_OK) {
        if (a.pipe >= 0) {
            xhci_isoch_close(a.pipe);
        }
        a.pipe = -1;
        return rc;
    }
    a.ring = mmu_phys_to_virt(ring->buffer_at);
    a.ring_bytes = ring->periods * ring->period_bytes;
    a.period_bytes = ring->period_bytes;
    a.rate = rate;
    a.carry = a.read_at = a.next = a.oldest = a.in_flight = 0;
    a.sent_bytes = a.periods_told = 0;
    a.starts++;
    a.feeding = a.playing = true;
    return KERR_OK;
}

static int serve(void *self, uint32_t *periods_done) {
    uint64_t periods = a.period_bytes != 0 ? a.sent_bytes / a.period_bytes : 0;
    (void)self;
    *periods_done = (uint32_t)(periods - a.periods_told);
    a.periods_told = periods;
    return a.there || !a.playing ? KERR_OK : KERR_NODEV;
}

static uint32_t offset(void *self) {
    (void)self;
    return a.ring_bytes != 0 ? (uint32_t)(a.sent_bytes % a.ring_bytes) : 0;
}

static void wind_down(void *self) {
    (void)self;
    a.feeding = false; /* what is queued goes out; nothing more is taken from the ring */
}

static bool still_playing(void *self) {
    (void)self;
    return a.there && a.playing && a.in_flight != 0;
}

static int stop(void *self) {
    (void)self;
    a.playing = a.feeding = false;
    if (a.pipe >= 0) {
        xhci_isoch_close(a.pipe);
        a.pipe = -1;
    }
    if (a.there) {
        (void)select_setting(0);
    }
    return KERR_OK;
}

/* ── coming and going ──────────────────────────────────────────────────── */

/* Whether device `d` has a playback stream; its configuration read into `buf`. */
static bool plays(uint32_t d, uint8_t *buf, struct usbaudio_stream *s) {
    struct xhci_setup get = {0x80u, 6u, 0x0200u, 0, 9u};
    uint32_t total;
    if (xhci_control(d, &get, buf) != KERR_OK) {
        return false;
    }
    total = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8);
    get.length = (uint16_t)(total < 9u ? 9u : total > CONFIG_ROOM ? CONFIG_ROOM : total);
    return xhci_control(d, &get, buf) == KERR_OK && usbaudio_find(buf, get.length, false, s) == KERR_OK;
}

/* /dev/pcm1 and the feeding thread, made the first time a sound device is seen. */
static int make_it_known(void) {
    static const struct pcm_port port = {.takes_rate = takes_rate, .start = start, .serve = serve, .offset = offset,
                                         .wind_down = wind_down, .still_playing = still_playing, .stop = stop};
    int rc;
    if (a.known) {
        return KERR_OK;
    }
    a.packets = xhci_dma_page(&a.packets_phys);
    rc = a.packets == NULL ? KERR_NOMEM : pcmdev_install(PCM_NUMBER, &port);
    rc = rc != KERR_OK ? rc : sched_start_kernel_thread("usbaudio", keep_feeding, NULL, 0u);
    a.known = rc == KERR_OK;
    return rc;
}

int usbaudio_attach(uint32_t device) {
    uint8_t *buf = a.there ? NULL : kmalloc(CONFIG_ROOM);
    struct usbaudio_stream s;
    struct xhci_setup configure = {0x00u, USB_SET_CONFIGURATION, 0, 0, 0};
    int rc = KERR_NOENT;
    if (buf != NULL && plays(device, buf, &s)) {
        configure.value = s.configuration;
        rc = xhci_control(device, &configure, NULL);
        rc = rc != KERR_OK ? rc : make_it_known();
    }
    kfree(buf);
    if (rc == KERR_OK) {
        a.stream = s;
        a.device = device;
        a.there = true;
        kprintf("usbaudio: a sound device, playback on endpoint %02x (interface %u setting %u, %u-byte packets) as /dev/pcm%u\n",
                s.endpoint, s.interface, s.setting, s.max_packet, PCM_NUMBER);
    }
    return a.there && rc != KERR_OK ? KERR_BUSY : rc;
}

bool usbaudio_gone(uint32_t device) {
    if (!a.there || a.device != device) {
        return false;
    }
    a.there = false; /* the thread stops feeding; a holder's next look answers ENODEV */
    kprintf("usbaudio: the sound device was pulled out\n");
    return true;
}

uint32_t usbaudio_text(char *out, uint32_t room) {
    uint64_t packets = 0, late = 0, failed = 0;
    if (!a.there) {
        return (uint32_t)kfmt_snprintf(out, room, "present: no\n");
    }
    xhci_isoch_counts(a.pipe, &packets, &late, &failed);
    return (uint32_t)kfmt_snprintf(out, room,
                                   "present: yes\nplayback_endpoint: %02x\nmax_packet: %u\nplaying: %s\nrate: %u\nstarts: %llu\n"
                                   "packets_sent: %llu\nframes_late: %llu\npackets_failed: %llu\n",
                                   a.stream.endpoint, a.stream.max_packet, a.playing ? "yes" : "no", a.rate,
                                   (unsigned long long)a.starts, (unsigned long long)a.packets_sent,
                                   (unsigned long long)late, (unsigned long long)failed);
}
