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
/* Real-time, as the keyboard's thread is (40) and for the same reason: sound
 * goes out however busy the processors are. At an ordinary priority the
 * Sound Blaster's endpoint ran dry 12 times in a few minutes (2026-12-29). */
#define FEED_PRIORITY 41u
#define USB_SET_CONFIGURATION 9u
#define USB_SET_INTERFACE 11u
#define FIRST_PCM_NUMBER 1u /* /dev/pcm1 and on: 0 is the board's jack */

struct usb_sound {
    bool known;    /* its /dev/pcm<n> is installed */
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
};

/* The sound devices there is room for: the first is /dev/pcm1, the second
 * /dev/pcm2. A device takes the first place nothing is plugged into. */
static struct usb_sound sounds[USBAUDIO_MAX];
static bool feeding_thread_runs;

/* ── the feeding ───────────────────────────────────────────────────────── */

/* One packet filled from the ring and queued: a millisecond of frames. */
static bool queue_a_packet(struct usb_sound *u) {
    uint32_t slot = u->next % SLOTS, bytes = usbaudio_packet_frames(u->rate, &u->carry) * 4u;
    uint8_t *to = u->packets + slot * SLOT_BYTES;
    bytes = bytes > SLOT_BYTES ? SLOT_BYTES : bytes;
    for (uint32_t i = 0; i < bytes; i++) {
        to[i] = u->feeding ? u->ring[(u->read_at + i) % u->ring_bytes] : 0u;
    }
    if (xhci_isoch_queue(u->pipe, u->packets_phys + slot * SLOT_BYTES, bytes) != KERR_OK) {
        return false;
    }
    u->size[slot] = (uint16_t)bytes;
    u->read_at = (u->read_at + bytes) % u->ring_bytes;
    u->next++;
    u->in_flight++;
    return true;
}

/* What the controller has finished with counted, and the queue filled again. */
static void feed(struct usb_sound *u) {
    for (uint32_t done = xhci_isoch_done(u->pipe); done != 0 && u->in_flight != 0; done--) {
        u->sent_bytes += u->size[u->oldest % SLOTS];
        u->oldest++;
        u->in_flight--;
        u->packets_sent++;
    }
    while (u->feeding && u->in_flight < AHEAD && queue_a_packet(u)) {
    }
}

/* The usbaudio thread: every two milliseconds, each device that plays. Ends never. */
static void keep_feeding(void *arg) {
    (void)arg;
    for (;;) {
        (void)sched_sleep_until(timer_ns() + FEED_NS);
        for (uint32_t i = 0; i < USBAUDIO_MAX; i++) {
            struct usb_sound *u = &sounds[i];
            if (u->playing && u->there) {
                feed(u);
            }
        }
    }
}

/* ── the sound server's port ───────────────────────────────────────────── */

static bool takes_rate(void *self, uint32_t rate) {
    struct usb_sound *u = self;
    uint32_t largest = (rate + 999u) / 1000u * 4u; /* the most bytes one millisecond takes */
    return u->there && usbaudio_takes(&u->stream, rate) && largest <= SLOT_BYTES && largest <= u->stream.max_packet;
}

/* The stream's setting selected (0: none, which silences the endpoint). */
static int select_setting(struct usb_sound *u, uint8_t setting) {
    struct xhci_setup set = {0x01u, USB_SET_INTERFACE, setting, u->stream.interface, 0};
    return xhci_control(u->device, &set, NULL);
}

static int set_the_rate(struct usb_sound *u, uint32_t rate) {
    struct usbaudio_request r = usbaudio_set_rate(u->stream.endpoint, rate);
    struct xhci_setup set = {r.type, r.request, r.value, r.index, r.length};
    return u->stream.rate_is_set ? xhci_control(u->device, &set, r.data) : KERR_OK;
}

/* The stream's isochronous endpoint made ready at the device's speed. */
static int open_the_endpoint(struct usb_sound *u) {
    struct xhci_device info;
    int rc = xhci_device_info(u->device, &info);
    return rc != KERR_OK ? rc
                         : xhci_isoch_open(u->device, u->stream.endpoint, u->stream.max_packet,
                                           usbdesc_xhci_interval(info.speed, u->stream.b_interval));
}

static int start(void *self, uint32_t rate, const struct pcm_ring *ring) {
    struct usb_sound *u = self;
    int rc;
    if (!u->there) {
        return KERR_NODEV;
    }
    u->pipe = open_the_endpoint(u);
    rc = u->pipe < 0 ? u->pipe : select_setting(u, u->stream.setting);
    rc = rc != KERR_OK ? rc : set_the_rate(u, rate);
    if (rc != KERR_OK) {
        if (u->pipe >= 0) {
            xhci_isoch_close(u->pipe);
        }
        u->pipe = -1;
        return rc;
    }
    u->ring = mmu_phys_to_virt(ring->buffer_at);
    u->ring_bytes = ring->periods * ring->period_bytes;
    u->period_bytes = ring->period_bytes;
    u->rate = rate;
    u->carry = u->read_at = u->next = u->oldest = u->in_flight = 0;
    u->sent_bytes = u->periods_told = 0;
    u->starts++;
    u->feeding = u->playing = true;
    return KERR_OK;
}

static int serve(void *self, uint32_t *periods_done) {
    struct usb_sound *u = self;
    uint64_t periods = u->period_bytes != 0 ? u->sent_bytes / u->period_bytes : 0;
    *periods_done = (uint32_t)(periods - u->periods_told);
    u->periods_told = periods;
    return u->there || !u->playing ? KERR_OK : KERR_NODEV;
}

static uint32_t offset(void *self) {
    struct usb_sound *u = self;
    return u->ring_bytes != 0 ? (uint32_t)(u->sent_bytes % u->ring_bytes) : 0;
}

static void wind_down(void *self) {
    struct usb_sound *u = self;
    u->feeding = false; /* what is queued goes out; nothing more is taken from the ring */
}

static bool still_playing(void *self) {
    struct usb_sound *u = self;
    return u->there && u->playing && u->in_flight != 0;
}

static int stop(void *self) {
    struct usb_sound *u = self;
    u->playing = u->feeding = false;
    if (u->pipe >= 0) {
        xhci_isoch_close(u->pipe);
        u->pipe = -1;
    }
    if (u->there) {
        (void)select_setting(u, 0);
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

/* The place's /dev/pcm<n>, and the feeding thread, made the first time they are needed. */
static int make_it_known(struct usb_sound *u) {
    struct pcm_port port = {.takes_rate = takes_rate, .start = start, .serve = serve, .offset = offset,
                            .wind_down = wind_down, .still_playing = still_playing, .stop = stop, .self = u};
    int rc = KERR_OK;
    if (u->packets == NULL) {
        u->packets = xhci_dma_page(&u->packets_phys);
    }
    if (u->packets == NULL) {
        return KERR_NOMEM;
    }
    if (!u->known) {
        rc = pcmdev_install(FIRST_PCM_NUMBER + (uint32_t)(u - sounds), &port);
        u->known = rc == KERR_OK;
    }
    if (rc == KERR_OK && !feeding_thread_runs) {
        rc = sched_start_kernel_thread("usbaudio", keep_feeding, NULL, FEED_PRIORITY);
        feeding_thread_runs = rc == KERR_OK;
    }
    return rc;
}

/* The first place nothing is plugged into, or NULL; NULL too when `device` has one already. */
static struct usb_sound *place_for(uint32_t device) {
    struct usb_sound *spare = NULL;
    for (uint32_t i = USBAUDIO_MAX; i > 0; i--) {
        if (sounds[i - 1u].there && sounds[i - 1u].device == device) {
            return NULL;
        }
        spare = sounds[i - 1u].there ? spare : &sounds[i - 1u];
    }
    return spare;
}

int usbaudio_attach(uint32_t device) {
    struct usb_sound *u = place_for(device);
    uint8_t *buf = u != NULL ? kmalloc(CONFIG_ROOM) : NULL;
    struct usbaudio_stream s;
    struct xhci_setup configure = {0x00u, USB_SET_CONFIGURATION, 0, 0, 0};
    int rc = u == NULL ? KERR_BUSY : KERR_NOENT;
    if (buf != NULL && plays(device, buf, &s)) {
        configure.value = s.configuration;
        rc = xhci_control(device, &configure, NULL);
        rc = rc != KERR_OK ? rc : make_it_known(u);
    }
    kfree(buf);
    if (rc == KERR_OK) {
        u->stream = s;
        u->device = device;
        u->pipe = -1;
        u->there = true;
        kprintf("usbaudio: a sound device, playback on endpoint %02x (interface %u setting %u, %u-byte packets) as /dev/pcm%u\n",
                s.endpoint, s.interface, s.setting, s.max_packet, FIRST_PCM_NUMBER + (uint32_t)(u - sounds));
    }
    return rc;
}

bool usbaudio_gone(uint32_t device) {
    for (uint32_t i = 0; i < USBAUDIO_MAX; i++) {
        if (sounds[i].there && sounds[i].device == device) {
            sounds[i].there = false; /* the thread stops feeding; a holder's next look answers ENODEV */
            kprintf("usbaudio: the sound device of /dev/pcm%u was pulled out\n", FIRST_PCM_NUMBER + i);
            return true;
        }
    }
    return false;
}

/* One device's lines of /proc/usbaudio. */
static uint32_t sound_text(const struct usb_sound *u, char *out, uint32_t room) {
    uint64_t packets = 0, late = 0, failed = 0;
    struct xhci_device info = {0};
    (void)xhci_device_info(u->device, &info);
    xhci_isoch_counts(u->pipe, &packets, &late, &failed);
    return (uint32_t)kfmt_snprintf(out, room,
                                   "device: /dev/pcm%u\nids: %04x:%04x\nplayback_endpoint: %02x\nmax_packet: %u\nplaying: %s\nrate: %u\nstarts: %llu\n"
                                   "packets_sent: %llu\nframes_late: %llu\npackets_failed: %llu\n",
                                   FIRST_PCM_NUMBER + (uint32_t)(u - sounds), info.vendor, info.product, u->stream.endpoint,
                                   u->stream.max_packet,
                                   u->playing ? "yes" : "no", u->rate, (unsigned long long)u->starts,
                                   (unsigned long long)u->packets_sent, (unsigned long long)late, (unsigned long long)failed);
}

uint32_t usbaudio_text(char *out, uint32_t room) {
    uint32_t at = 0, there = 0;
    for (uint32_t i = 0; i < USBAUDIO_MAX; i++) {
        there += sounds[i].there ? 1u : 0u;
    }
    at = (uint32_t)kfmt_snprintf(out, room, "present: %s\ndevices: %u\n", there != 0 ? "yes" : "no", there);
    for (uint32_t i = 0; i < USBAUDIO_MAX && at < room; i++) {
        if (sounds[i].there) {
            at += sound_text(&sounds[i], out + at, room - at);
        }
    }
    return at < room ? at : room;
}
