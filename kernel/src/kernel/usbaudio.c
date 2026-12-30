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

#define CONFIG_ROOM 4096u /* a webcam's configuration is over 2,000 bytes, its microphones after its pictures */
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
#define FIRST_NUMBER 1u /* /dev/pcm1, /dev/mic1 and on: pcm0 is the board's jack */

struct usb_sound;

/* One direction of a sound device: its stream, the holder's ring, and the
 * packets between them. `moved_bytes` is of the ring: played out of it, or
 * recorded into it. */
struct flow {
    struct usb_sound *of;
    bool capture;
    bool has;      /* the device plugged in has a stream this way */
    bool known;    /* its /dev node is installed */
    struct usbaudio_stream stream;
    int pipe;      /* the isochronous endpoint while running; -1 otherwise */
    bool running, feeding;
    uint32_t rate, carry;
    uint8_t *ring; /* the holder's ring, and its shape */
    uint32_t ring_bytes, period_bytes;
    uint32_t at;         /* where in the ring the next packet is taken from, or put */
    uint8_t *packets;    /* SLOTS buffers of SLOT_BYTES */
    phys_t packets_phys;
    uint16_t size[SLOTS]; /* the bytes of each packet queued, by slot */
    uint32_t next, oldest, in_flight;
    uint64_t moved_bytes, periods_told;
    uint64_t starts, packets_done;
};

/* The sound devices there is room for: the first is /dev/pcm1 and
 * /dev/mic1, and so on. A device takes the first place nothing is plugged into. */
static struct usb_sound {
    bool there; /* a device is plugged in */
    uint32_t device;
    char name[USBAUDIO_NAME]; /* its own, from its product string; "" when it gives none */
    struct usbaudio_control way[USBAUDIO_CONTROLS]; /* the units between its microphone and what is recorded */
    uint32_t way_count;
    uint8_t control_interface;
    struct flow out, in;
} sounds[USBAUDIO_MAX];

static bool feeding_thread_runs;

/* Whether a device is plugged into the flow's place and has a stream that
 * way. A place nothing was ever plugged into has no `of` yet. */
static bool flow_is_live(const struct flow *f) {
    return f->of != NULL && f->of->there && f->has;
}

/* ── playing: the ring into packets ────────────────────────────────────── */

/* One packet filled from the ring and queued: a millisecond of frames. */
static bool queue_a_packet_out(struct flow *f) {
    uint32_t slot = f->next % SLOTS, bytes = usbaudio_packet_frames(f->rate, &f->carry) * 4u;
    uint8_t *to = f->packets + slot * SLOT_BYTES;
    bytes = bytes > SLOT_BYTES ? SLOT_BYTES : bytes;
    for (uint32_t i = 0; i < bytes; i++) {
        to[i] = f->feeding ? f->ring[(f->at + i) % f->ring_bytes] : 0u;
    }
    if (xhci_isoch_queue(f->pipe, f->packets_phys + slot * SLOT_BYTES, bytes) != KERR_OK) {
        return false;
    }
    f->size[slot] = (uint16_t)bytes;
    f->at = (f->at + bytes) % f->ring_bytes;
    f->next++;
    f->in_flight++;
    return true;
}

/* What the controller has sent counted, and the queue filled again. */
static void feed_out(struct flow *f) {
    for (uint32_t done = xhci_isoch_done(f->pipe); done != 0 && f->in_flight != 0; done--) {
        f->moved_bytes += f->size[f->oldest % SLOTS];
        f->oldest++;
        f->in_flight--;
        f->packets_done++;
    }
    while (f->feeding && f->in_flight < AHEAD && queue_a_packet_out(f)) {
    }
}

/* ── recording: packets into the ring ──────────────────────────────────── */

/* One received packet's frames put into the ring as stereo: a one-channel
 * microphone's sample goes to both sides. */
static void take_a_packet_in(struct flow *f, const uint8_t *from, uint32_t bytes) {
    uint32_t frame = 2u * f->stream.channels;
    for (uint32_t i = 0; i + frame <= bytes; i += frame) {
        const uint8_t *right = from + i + (f->stream.channels == 2u ? 2u : 0u);
        uint8_t *to = f->ring + f->at;
        to[0] = from[i], to[1] = from[i + 1u], to[2] = right[0], to[3] = right[1];
        f->at = (f->at + 4u) % f->ring_bytes;
        f->moved_bytes += 4u;
    }
}

/* What the device has sent taken into the ring, and empty packets queued for more. */
static void feed_in(struct flow *f) {
    uint16_t got[SLOTS];
    uint32_t done = xhci_isoch_received(f->pipe, got, SLOTS);
    for (uint32_t i = 0; i < done && f->in_flight != 0; i++) {
        uint32_t bytes = got[i] > SLOT_BYTES ? SLOT_BYTES : got[i];
        take_a_packet_in(f, f->packets + (f->oldest % SLOTS) * SLOT_BYTES, bytes);
        f->oldest++;
        f->in_flight--;
        f->packets_done++;
    }
    while (f->feeding && f->in_flight < AHEAD &&
           xhci_isoch_queue(f->pipe, f->packets_phys + (f->next % SLOTS) * SLOT_BYTES, f->stream.max_packet) == KERR_OK) {
        f->next++;
        f->in_flight++;
    }
}

static void feed(struct flow *f) {
    if (f->running && flow_is_live(f)) {
        f->capture ? feed_in(f) : feed_out(f);
    }
}

/* Whether any stream runs: the thread has something to do. */
static bool something_runs(void) {
    for (uint32_t i = 0; i < USBAUDIO_MAX; i++) {
        if (sounds[i].there && (sounds[i].out.running || sounds[i].in.running)) {
            return true;
        }
    }
    return false;
}

/* The usbaudio thread: every two milliseconds, each stream that runs, and
 * **asleep with no deadline while none does** (`start` wakes it): a
 * real-time thread that woke 500 times a second for nothing took a hart
 * from a program each time (plan K4.2, 2026-12-29). Ends never. */
static void keep_feeding(void *arg) {
    (void)arg;
    for (;;) {
        if (!something_runs()) {
            (void)sched_wait_on(sounds, 0);
            continue;
        }
        (void)sched_sleep_until(timer_ns() + FEED_NS);
        for (uint32_t i = 0; i < USBAUDIO_MAX; i++) {
            feed(&sounds[i].out);
            feed(&sounds[i].in);
        }
    }
}

/* ── the sound server's port ───────────────────────────────────────────── */

/* Whether a millisecond at `rate` fits the endpoint's packet and ours. */
static bool takes_rate(void *self, uint32_t rate) {
    const struct flow *f = self;
    uint32_t largest = (rate + 999u) / 1000u * 2u * f->stream.channels; /* the most bytes one millisecond takes */
    return flow_is_live(f) && usbaudio_takes(&f->stream, rate) && largest <= SLOT_BYTES &&
           largest <= f->stream.max_packet && f->stream.max_packet <= SLOT_BYTES;
}

/* The stream's setting selected (0: none, which silences the endpoint). */
static int select_setting(const struct flow *f, uint8_t setting) {
    struct xhci_setup set = {0x01u, USB_SET_INTERFACE, setting, f->stream.interface, 0};
    return xhci_control(f->of->device, &set, NULL);
}

static int set_the_rate(const struct flow *f, uint32_t rate) {
    struct usbaudio_request r = usbaudio_set_rate(f->stream.endpoint, rate);
    struct xhci_setup set = {r.type, r.request, r.value, r.index, r.length};
    return f->stream.rate_is_set ? xhci_control(f->of->device, &set, r.data) : KERR_OK;
}

/* The stream's isochronous endpoint made ready at the device's speed. */
static int open_the_endpoint(const struct flow *f) {
    struct xhci_device info;
    int rc = xhci_device_info(f->of->device, &info);
    return rc != KERR_OK ? rc
                         : xhci_isoch_open(f->of->device, f->stream.endpoint, f->stream.max_packet,
                                           usbdesc_xhci_interval(info.speed, f->stream.b_interval));
}

/* The endpoint, the interface's setting and the rate; the pipe closed again when one fails. */
static int open_the_stream(struct flow *f, uint32_t rate) {
    int rc;
    f->pipe = open_the_endpoint(f);
    rc = f->pipe < 0 ? f->pipe : select_setting(f, f->stream.setting);
    rc = rc != KERR_OK ? rc : set_the_rate(f, rate);
    if (rc != KERR_OK && f->pipe >= 0) {
        xhci_isoch_close(f->pipe);
    }
    f->pipe = rc != KERR_OK ? -1 : f->pipe;
    return rc;
}

static int start(void *self, uint32_t rate, const struct pcm_ring *ring) {
    struct flow *f = self;
    int rc = flow_is_live(f) ? open_the_stream(f, rate) : KERR_NODEV;
    if (rc != KERR_OK) {
        return rc;
    }
    f->ring = mmu_phys_to_virt(ring->buffer_at);
    f->ring_bytes = ring->periods * ring->period_bytes;
    f->period_bytes = ring->period_bytes;
    f->rate = rate;
    f->carry = f->at = f->next = f->oldest = f->in_flight = 0;
    f->moved_bytes = f->periods_told = 0;
    f->starts++;
    f->feeding = f->running = true;
    (void)sched_wake_on(sounds, 1u); /* the feeding thread, asleep while nothing ran */
    return KERR_OK;
}

static int serve(void *self, uint32_t *periods_done) {
    struct flow *f = self;
    uint64_t periods = f->period_bytes != 0 ? f->moved_bytes / f->period_bytes : 0;
    *periods_done = (uint32_t)(periods - f->periods_told);
    f->periods_told = periods;
    return flow_is_live(f) || !f->running ? KERR_OK : KERR_NODEV;
}

static uint32_t offset(void *self) {
    const struct flow *f = self;
    return f->ring_bytes != 0 ? (uint32_t)(f->moved_bytes % f->ring_bytes) : 0;
}

static void wind_down(void *self) {
    struct flow *f = self;
    f->feeding = false; /* what is queued goes out; nothing more is taken from the ring, or asked for */
}

static bool still_playing(void *self) {
    const struct flow *f = self;
    return !f->capture && flow_is_live(f) && f->running && f->in_flight != 0;
}

static int stop(void *self) {
    struct flow *f = self;
    f->running = f->feeding = false;
    if (f->pipe >= 0) {
        xhci_isoch_close(f->pipe);
        f->pipe = -1;
    }
    if (flow_is_live(f)) {
        (void)select_setting(f, 0);
    }
    return KERR_OK;
}

/* ── coming and going ──────────────────────────────────────────────────── */

/* Device `d`'s configuration read into `buf`: its length, 0 when it could not be read. */
static uint32_t read_the_configuration(uint32_t d, uint8_t *buf) {
    struct xhci_setup get = {0x80u, 6u, 0x0200u, 0, 9u};
    uint32_t total;
    if (xhci_control(d, &get, buf) != KERR_OK && xhci_control(d, &get, buf) != KERR_OK) {
        return 0; /* asked twice: a webcam (Logitech C922) babbles at the first request one boot in two */
    }
    total = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8);
    get.length = (uint16_t)(total < 9u ? 9u : total > CONFIG_ROOM ? CONFIG_ROOM : total);
    return xhci_control(d, &get, buf) == KERR_OK ? get.length : 0u;
}

/* The flow's /dev node made the first time a device has a stream that way. */
static int make_it_known(struct flow *f, uint32_t place) {
    struct pcm_port port = {.takes_rate = takes_rate, .start = start, .serve = serve, .offset = offset,
                            .wind_down = wind_down, .still_playing = still_playing, .stop = stop, .self = f,
                            .capture = f->capture};
    int rc = KERR_OK;
    if (f->packets == NULL) {
        f->packets = xhci_dma_page(&f->packets_phys);
    }
    if (f->packets == NULL) {
        return KERR_NOMEM;
    }
    if (!f->known) {
        rc = pcmdev_install(FIRST_NUMBER + place, &port);
        f->known = rc == KERR_OK;
    }
    return rc;
}

static int start_the_feeding_thread(void) {
    int rc = feeding_thread_runs ? KERR_OK : sched_start_kernel_thread("usbaudio", keep_feeding, NULL, FEED_PRIORITY);
    feeding_thread_runs = rc == KERR_OK;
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

/* One direction of a device taken into the place when its configuration has such a stream. */
static bool take_a_flow(struct usb_sound *u, struct flow *f, bool capture, const uint8_t *config, uint32_t len) {
    struct usbaudio_stream s;
    f->of = u;
    f->capture = capture;
    f->pipe = -1;
    f->has = false;
    if (usbaudio_find(config, len, capture, &s) != KERR_OK) {
        return false;
    }
    f->stream = s;
    f->has = make_it_known(f, (uint32_t)(u - sounds)) == KERR_OK;
    return f->has;
}

/* What was found said: one line a direction. */
static void say_what_came(const struct usb_sound *u) {
    uint32_t number = FIRST_NUMBER + (uint32_t)(u - sounds);
    if (u->out.has) {
        kprintf("usbaudio: /dev/pcm%u: playback on endpoint %02x (interface %u setting %u, %u-byte packets)\n", number,
                u->out.stream.endpoint, u->out.stream.interface, u->out.stream.setting, u->out.stream.max_packet);
    }
    if (u->in.has) {
        kprintf("usbaudio: /dev/mic%u: recording on endpoint %02x (interface %u setting %u, %u channel(s), %u-byte packets)\n",
                number, u->in.stream.endpoint, u->in.stream.interface, u->in.stream.setting, u->in.stream.channels,
                u->in.stream.max_packet);
    }
}

#define UAC_SET_CUR 0x01u
#define UAC_GET_MAX 0x83u
#define UAC_MUTE 0x0100u   /* a feature unit's controls, in the request's value: the control, then the channel (0: master) */
#define UAC_VOLUME 0x0200u

/* A feature unit on the microphone's way: not muted, and as loud as it goes. */
static void open_a_feature_unit(const struct usb_sound *u, const struct usbaudio_control *c) {
    uint16_t where = (uint16_t)(((uint32_t)c->unit << 8) | u->control_interface);
    struct xhci_setup mute = {0x21u, UAC_SET_CUR, UAC_MUTE, where, 1u};
    struct xhci_setup most = {0xa1u, UAC_GET_MAX, UAC_VOLUME, where, 2u};
    struct xhci_setup level = {0x21u, UAC_SET_CUR, UAC_VOLUME, where, 2u};
    uint8_t off = 0, value[2] = {0, 0};
    if (c->mute) {
        (void)xhci_control(u->device, &mute, &off);
    }
    if (c->volume && xhci_control(u->device, &most, value) == KERR_OK) {
        (void)xhci_control(u->device, &level, value);
    }
}

/* **The microphone chosen and made to be heard**: a selector on its way is
 * set to the microphone's input, a feature unit unmuted and turned up. A
 * device may start with another input chosen or with the microphone muted,
 * and then records only zeros. A request the device refuses is left at that. */
static void open_the_way_to_the_microphone(const struct usb_sound *u) {
    for (uint32_t i = 0; i < u->way_count; i++) {
        const struct usbaudio_control *c = &u->way[i];
        struct xhci_setup choose = {0x21u, UAC_SET_CUR, 0, (uint16_t)(((uint32_t)c->unit << 8) | u->control_interface), 1u};
        uint8_t pin = c->pin;
        if (c->kind == USBAUDIO_SELECTOR) {
            (void)xhci_control(u->device, &choose, &pin);
        } else {
            open_a_feature_unit(u, c);
        }
    }
    if (u->way_count != 0) {
        kprintf("usbaudio: /dev/mic%u: %u unit(s) on the microphone's way set (the first: %s %u)\n",
                FIRST_NUMBER + (uint32_t)(u - sounds), u->way_count,
                u->way[0].kind == USBAUDIO_SELECTOR ? "selector" : "feature unit", u->way[0].unit);
    }
}

/* The device's own name: the product string its device descriptor points to, in English. */
static void read_the_name(struct usb_sound *u) {
    uint8_t bytes[64];
    struct xhci_setup device = {0x80u, 6u, 0x0100u, 0, 18u};
    struct xhci_setup string = {0x80u, 6u, 0x0300u, 0x0409u, sizeof bytes};
    u->name[0] = '\0';
    if (xhci_control(u->device, &device, bytes) != KERR_OK || bytes[15] == 0) {
        return; /* no product string */
    }
    string.value = (uint16_t)(0x0300u | bytes[15]);
    for (uint32_t i = 0; i < sizeof bytes; i++) {
        bytes[i] = 0;
    }
    if (xhci_control(u->device, &string, bytes) == KERR_OK) {
        (void)usbaudio_name(bytes, sizeof bytes, u->name);
    }
}

int usbaudio_attach(uint32_t device) {
    struct usb_sound *u = place_for(device);
    uint8_t *buf = u != NULL ? kmalloc(CONFIG_ROOM) : NULL;
    uint32_t len = buf != NULL ? read_the_configuration(device, buf) : 0;
    struct xhci_setup configure = {0x00u, USB_SET_CONFIGURATION, len >= 9u ? buf[5] : 0u, 0, 0};
    bool plays, records;
    if (len == 0) {
        kfree(buf);
        return u == NULL ? KERR_BUSY : KERR_NOENT;
    }
    u->device = device;
    plays = take_a_flow(u, &u->out, false, buf, len);
    records = take_a_flow(u, &u->in, true, buf, len);
    u->way_count = records ? usbaudio_capture_controls(buf, len, u->in.stream.terminal, &u->control_interface, u->way) : 0u;
    kfree(buf);
    if ((!plays && !records) || xhci_control(device, &configure, NULL) != KERR_OK || start_the_feeding_thread() != KERR_OK) {
        u->out.has = u->in.has = false;
        return KERR_NOENT;
    }
    u->there = true;
    open_the_way_to_the_microphone(u);
    read_the_name(u);
    say_what_came(u);
    return KERR_OK;
}

bool usbaudio_gone(uint32_t device) {
    for (uint32_t i = 0; i < USBAUDIO_MAX; i++) {
        if (sounds[i].there && sounds[i].device == device) {
            sounds[i].there = false; /* the thread stops feeding; a holder's next look answers ENODEV */
            kprintf("usbaudio: the sound device of place %u was pulled out\n", FIRST_NUMBER + i);
            return true;
        }
    }
    return false;
}

/* One direction's lines of /proc/usbaudio. */
static uint32_t flow_text(const struct flow *f, char *out, uint32_t room) {
    uint64_t packets = 0, late = 0, failed = 0;
    struct xhci_device info = {0};
    (void)xhci_device_info(f->of->device, &info);
    xhci_isoch_counts(f->pipe, &packets, &late, &failed);
    return (uint32_t)kfmt_snprintf(out, room,
                                   "device: /dev/%s%u\nids: %04x:%04x\nname: %s\nendpoint: %02x\nchannels: %u\nmax_packet: %u\nrunning: %s\n"
                                   "rate: %u\nstarts: %llu\npackets: %llu\nframes_late: %llu\npackets_failed: %llu\n",
                                   f->capture ? "mic" : "pcm", FIRST_NUMBER + (uint32_t)(f->of - sounds), info.vendor,
                                   info.product, f->of->name[0] != '\0' ? f->of->name : "-", f->stream.endpoint, f->stream.channels, f->stream.max_packet,
                                   f->running ? "yes" : "no", f->rate, (unsigned long long)f->starts,
                                   (unsigned long long)f->packets_done, (unsigned long long)late, (unsigned long long)failed);
}

uint32_t usbaudio_text(char *out, uint32_t room) {
    uint32_t at = 0, there = 0;
    for (uint32_t i = 0; i < USBAUDIO_MAX; i++) {
        there += sounds[i].there ? 1u : 0u;
    }
    at = (uint32_t)kfmt_snprintf(out, room, "present: %s\ndevices: %u\n", there != 0 ? "yes" : "no", there);
    for (uint32_t i = 0; i < 2u * USBAUDIO_MAX && at < room; i++) {
        const struct flow *f = (i & 1u) == 0 ? &sounds[i / 2u].out : &sounds[i / 2u].in;
        if (flow_is_live(f)) {
            at += flow_text(f, out + at, room - at);
        }
    }
    return at < room ? at : room;
}
