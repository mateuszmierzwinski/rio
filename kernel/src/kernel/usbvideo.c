#include "kernel/usbvideo.h"

#include <stddef.h>

#include "arch/riscv/mmu.h"
#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/usbdesc.h"
#include "core/uvc.h"
#include "drivers/xhci.h"
#include "kernel/chardev.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

#define CONFIG_ROOM 4096u
#define PACKET_BYTES 4096u /* a slot: a page, for up to three transactions of 1,020 bytes a microframe */
#define SLOTS 64u          /* packet buffers, a page each */
#define AHEAD 48u          /* packets kept queued: six milliseconds of microframes */
#define FEED_NS 2000000ull
#define FEED_PRIORITY 39u  /* real-time, under the keyboard's and the sound's */
#define USB_SET_CONFIGURATION 9u
#define USB_SET_INTERFACE 11u
#define UVC_SET_CUR 0x01u
#define UVC_GET_CUR 0x81u
#define VS_PROBE 0x0100u
#define VS_COMMIT 0x0200u

static struct {
    bool known; /* /dev/video0 is installed and the thread runs */
    bool there; /* a camera is plugged in */
    uint32_t device;
    struct uvc_camera cam;
    struct file *holder;
    struct video_setup setup;   /* max_bytes 0: nothing settled */
    const struct uvc_alt *alt;  /* the endpoint's setting for it */
    int pipe;                   /* -1 unless running */
    bool running;
    uint8_t *packets;           /* SLOTS buffers of PACKET_BYTES */
    phys_t packets_phys;
    uint32_t next, oldest, in_flight;
    uint8_t *picture[2];        /* one being put together, one whole */
    phys_t picture_phys[2];
    uint32_t picture_pages;
    uint32_t whole, whole_bytes; /* which of the two is whole, and its length */
    uint64_t sequence, read_sequence; /* whole pictures so far; the one last read */
    struct uvc_assembler assembler;
    uint64_t packets_done, starts;
} v = {.pipe = -1};

/* ── the stream ────────────────────────────────────────────────────────── */

/* A whole picture: it changes places with the one handed out before, and the holder is told. */
static void a_picture_is_whole(void) {
    v.whole_bytes = v.assembler.bytes;
    v.whole ^= 1u;
    v.assembler.frame = v.picture[v.whole ^ 1u];
    v.sequence++;
    if (v.holder != NULL) {
        chardev_wake(v.holder);
    }
}

/* What the camera sent taken into the picture, and empty packets queued for more. */
static void feed(void) {
    uint16_t got[SLOTS];
    uint32_t done = xhci_isoch_received(v.pipe, got, SLOTS);
    for (uint32_t i = 0; i < done && v.in_flight != 0; i++) {
        uint32_t bytes = got[i] > PACKET_BYTES ? PACKET_BYTES : got[i];
        if (bytes != 0 && uvc_take_payload(&v.assembler, v.packets + (v.oldest % SLOTS) * PACKET_BYTES, bytes)) {
            a_picture_is_whole();
        }
        v.oldest++;
        v.in_flight--;
        v.packets_done++;
    }
    while (v.in_flight < AHEAD &&
           xhci_isoch_queue(v.pipe, v.packets_phys + (v.next % SLOTS) * PACKET_BYTES,
                            (uint32_t)v.alt->max_packet * v.alt->transactions) == KERR_OK) {
        v.next++;
        v.in_flight++;
    }
}

/* The usbvideo thread: every two milliseconds while the camera runs, and
 * **asleep with no deadline while it does not** (`start` wakes it): a
 * real-time thread that woke 500 times a second to find nothing running took
 * a hart from a program each time, since such a wake interrupts a busy hart
 * (plan K4.2, 2026-12-29). Ends never. */
static void keep_feeding(void *arg) {
    (void)arg;
    for (;;) {
        if (!(v.running && v.there)) {
            (void)sched_wait_on(&v, 0);
            continue;
        }
        (void)sched_sleep_until(timer_ns() + FEED_NS);
        if (v.running && v.there) {
            feed();
        }
    }
}

/* ── settling a format ─────────────────────────────────────────────────── */

/* A probe or commit block sent to, or read from, the streaming interface. */
static int video_control(uint8_t request, uint16_t which, uint8_t *block) {
    struct xhci_setup s = {(uint8_t)(request == UVC_GET_CUR ? 0xa1u : 0x21u), request, which, v.cam.interface, UVC_PROBE_BYTES};
    return xhci_control(v.device, &s, block);
}

/* The camera asked for the frame, its answer taken, and the answer committed. */
static int negotiate(const struct uvc_frame *f, uint32_t interval, uint32_t *max_frame, uint32_t *max_payload) {
    uint8_t block[UVC_PROBE_BYTES];
    int rc;
    uvc_probe(f, interval, block);
    rc = video_control(UVC_SET_CUR, VS_PROBE, block);
    rc = rc != KERR_OK ? rc : video_control(UVC_GET_CUR, VS_PROBE, block);
    if (rc != KERR_OK || !uvc_probe_answer(block, sizeof block, max_frame, max_payload)) {
        return rc != KERR_OK ? rc : KERR_IO;
    }
    return video_control(UVC_SET_CUR, VS_COMMIT, block);
}

static void free_the_pictures(void) {
    for (uint32_t i = 0; i < 2u; i++) {
        if (v.picture[i] != NULL) {
            (void)mem_free_pages(v.picture_phys[i], v.picture_pages);
            v.picture[i] = NULL;
        }
    }
    v.setup.max_bytes = 0;
}

/* Two pictures' memory of `bytes` each. */
static int make_the_pictures(uint32_t bytes) {
    free_the_pictures();
    v.picture_pages = (bytes + 4095u) / 4096u;
    for (uint32_t i = 0; i < 2u; i++) {
        if (mem_alloc_pages(v.picture_pages, 1, &v.picture_phys[i]) != KERR_OK) {
            free_the_pictures();
            return KERR_NOMEM;
        }
        v.picture[i] = mmu_phys_to_virt(v.picture_phys[i]);
    }
    return KERR_OK;
}

static void stop(void) {
    if (v.pipe >= 0) {
        struct xhci_setup idle = {0x01u, USB_SET_INTERFACE, 0, v.cam.interface, 0};
        v.running = false;
        xhci_isoch_close(v.pipe);
        v.pipe = -1;
        if (v.there) {
            (void)xhci_control(v.device, &idle, NULL);
        }
    }
    v.running = false;
}

/* The frame asked for, settled with the camera; its memory made. */
static int settle(struct video_setup *s) {
    const struct uvc_frame *f = uvc_frame_of(&v.cam, (uint8_t)s->format, (uint16_t)s->width, (uint16_t)s->height);
    uint32_t max_frame = 0, max_payload = 0;
    int rc;
    if (f == NULL || s->width > 65535u || s->height > 65535u || s->format > 255u) {
        return KERR_INVAL;
    }
    rc = negotiate(f, uvc_interval_for(f, s->fps), &max_frame, &max_payload);
    if (rc != KERR_OK) {
        return rc;
    }
    v.alt = uvc_alt_for(&v.cam, max_payload, 3u);
    if (v.alt == NULL || max_frame > VIDEO_PICTURE_MAX) {
        return v.alt == NULL ? KERR_NOSPC : KERR_FBIG; /* more a microframe than any setting carries; a picture too big to keep */
    }
    rc = make_the_pictures(max_frame);
    s->max_bytes = rc == KERR_OK ? max_frame : 0u;
    return rc;
}

static int32_t set_up(virt_t arg) {
    struct video_setup s;
    int rc;
    if (uspace_copy_in(&s, arg, sizeof s) != KERR_OK) {
        return KERR_FAULT;
    }
    if (!v.there || v.running) {
        return v.there ? KERR_BUSY : KERR_NODEV;
    }
    rc = settle(&s);
    if (rc != KERR_OK) {
        return rc;
    }
    v.setup = s;
    return uspace_copy_out(arg, &s, sizeof s);
}

/* **The camera keeps its rate in dim light**: with "auto-exposure priority"
 * on, as cameras start, a webcam lengthens its exposure when the room is
 * dark and sends half the pictures (15 a second where 30 were asked for:
 * Matt, 2026-12-29, in the evening). Told 0, it holds the rate and the
 * picture is darker. A camera without the control, or one that refuses, is
 * left as it is. */
static void hold_the_rate_in_dim_light(void) {
    struct xhci_setup set = {0x21u, UVC_SET_CUR, (uint16_t)(UVC_CT_AE_PRIORITY << 8),
                             (uint16_t)(((uint32_t)v.cam.camera_terminal << 8) | v.cam.control_interface), 1u};
    uint8_t off = 0;
    if (v.cam.exposure_priority && v.cam.camera_terminal != 0) {
        (void)xhci_control(v.device, &set, &off);
    }
}

static int32_t start(void) {
    struct xhci_setup select = {0x01u, USB_SET_INTERFACE, 0, v.cam.interface, 0};
    struct xhci_device info;
    int rc;
    if (!v.there || v.setup.max_bytes == 0 || v.running) {
        return !v.there ? KERR_NODEV : (v.running ? KERR_BUSY : KERR_INVAL);
    }
    rc = xhci_device_info(v.device, &info);
    v.pipe = rc != KERR_OK ? rc
                           : xhci_isoch_open_wide(v.device, v.alt->endpoint, v.alt->max_packet, v.alt->transactions,
                                                  usbdesc_xhci_interval(info.speed, v.alt->b_interval));
    if (v.pipe < 0) {
        rc = v.pipe;
        v.pipe = -1;
        return rc;
    }
    hold_the_rate_in_dim_light();
    v.assembler = (struct uvc_assembler){.frame = v.picture[v.whole ^ 1u], .room = v.setup.max_bytes};
    v.next = v.oldest = v.in_flight = 0;
    v.sequence = v.read_sequence = 0;
    select.value = v.alt->setting;
    rc = xhci_control(v.device, &select, NULL);
    v.running = rc == KERR_OK;
    v.starts += v.running ? 1u : 0u;
    (void)sched_wake_on(&v, 1u); /* the feeding thread, asleep while nothing ran */
    if (!v.running) {
        stop();
    }
    return rc;
}

/* ── /dev/video0 ───────────────────────────────────────────────────────── */

static int32_t video_open(struct file *f) {
    if (v.holder != NULL) {
        return KERR_BUSY;
    }
    v.holder = f;
    return KERR_OK;
}

static void video_release(struct file *f) {
    if (v.holder == f) {
        stop();
        free_the_pictures();
        v.holder = NULL;
    }
}

/* Every frame the camera offers, with the fastest it gives each. */
static int32_t list(virt_t arg) {
    static struct video_list l; /* too big for the stack; one holder at a time */
    l.count = 0;
    for (uint32_t i = 0; v.there && i < v.cam.frames && l.count < VIDEO_MODES; i++) {
        const struct uvc_frame *f = &v.cam.frame[i];
        l.mode[l.count++] = (struct video_mode){.format = f->format, .width = f->width, .height = f->height,
                                                .fps = 10000000u / f->interval[0]};
    }
    return v.there ? uspace_copy_out(arg, &l, sizeof l) : KERR_NODEV;
}

static int32_t status(virt_t arg) {
    struct video_status st = {.pictures = v.assembler.pictures, .dropped = v.assembler.dropped, .packets = v.packets_done,
                              .running = v.running ? 1u : 0u, .packet_bytes = v.alt != NULL ? v.alt->max_packet : 0u};
    return uspace_copy_out(arg, &st, sizeof st);
}

static int32_t video_ioctl(struct file *f, uint32_t request, virt_t arg) {
    (void)f;
    switch (request) {
    case VIDEO_LIST:
        return list(arg);
    case VIDEO_SETUP:
        return set_up(arg);
    case VIDEO_START:
        return start();
    case VIDEO_STOP:
        stop();
        return KERR_OK;
    case VIDEO_STATUS:
        return status(arg);
    default:
        return KERR_NOTTY;
    }
}

/* The newest whole picture, once: KERR_AGAIN (the read path sleeps on it)
 * until there is one newer than the last read. */
static int32_t video_read(struct file *f, void *buf, uint32_t n) {
    (void)f;
    if (!v.there || !v.running) {
        return v.there ? KERR_INVAL : KERR_NODEV;
    }
    if (v.sequence == v.read_sequence) {
        return KERR_AGAIN;
    }
    if (n < v.whole_bytes) {
        return KERR_INVAL;
    }
    if (uspace_copy_out((virt_t)(uintptr_t)buf, v.picture[v.whole], v.whole_bytes) != KERR_OK) {
        return KERR_FAULT;
    }
    v.read_sequence = v.sequence;
    return (int32_t)v.whole_bytes;
}

static uint32_t video_poll(struct file *f) {
    (void)f;
    return (!v.there ? EPOLLERR : 0u) | (v.running && v.sequence != v.read_sequence ? EPOLLIN : 0u);
}

static const struct file_ops video_ops = {
    .open = video_open,
    .release = video_release,
    .ioctl = video_ioctl,
    .read = video_read,
    .poll = video_poll,
};

/* ── coming and going ──────────────────────────────────────────────────── */

/* Device `d`'s configuration read into `buf`: its length, 0 when it could not be read. */
static uint32_t read_the_configuration(uint32_t d, uint8_t *buf) {
    struct xhci_setup get = {0x80u, 6u, 0x0200u, 0, 9u};
    uint32_t total;
    if (xhci_control(d, &get, buf) != KERR_OK && xhci_control(d, &get, buf) != KERR_OK) {
        return 0; /* asked twice: the C922 babbles at the first request one boot in two */
    }
    total = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8);
    get.length = (uint16_t)(total < 9u ? 9u : total > CONFIG_ROOM ? CONFIG_ROOM : total);
    return xhci_control(d, &get, buf) == KERR_OK ? get.length : 0u;
}

/* /dev/video0, the packets' memory and the thread, made the first time a camera is seen. */
static int make_it_known(void) {
    const struct chardev node = {.path = "/dev/video0", .ops = &video_ops, .owner = {.mode = 0600u}, .major = 240u, .minor = 32u};
    phys_t pages = 0;
    int rc;
    if (v.known) {
        return KERR_OK;
    }
    rc = mem_alloc_pages(SLOTS * PACKET_BYTES / 4096u, 16, &pages); /* aligned to 64 KiB: no packet crosses such a line */
    if (rc != KERR_OK) {
        return rc;
    }
    v.packets = mmu_phys_to_virt(pages);
    v.packets_phys = pages;
    rc = chardev_register(&node);
    rc = rc != KERR_OK ? rc : sched_start_kernel_thread("usbvideo", keep_feeding, NULL, FEED_PRIORITY);
    v.known = rc == KERR_OK;
    return rc;
}

int usbvideo_attach(uint32_t device) {
    static struct uvc_camera found; /* too big for the stack; attaches come one at a time */
    uint8_t *buf = v.there ? NULL : kmalloc(CONFIG_ROOM);
    uint32_t len = buf != NULL ? read_the_configuration(device, buf) : 0;
    struct xhci_setup configure = {0x00u, USB_SET_CONFIGURATION, 0, 0, 0};
    int rc = len != 0 && uvc_parse(buf, len, &found) == KERR_OK ? KERR_OK : KERR_NOENT;
    kfree(buf);
    if (rc != KERR_OK) {
        return v.there ? KERR_BUSY : KERR_NOENT;
    }
    configure.value = found.configuration;
    rc = xhci_control(device, &configure, NULL);
    rc = rc != KERR_OK ? rc : make_it_known();
    if (rc == KERR_OK) {
        v.cam = found;
        v.device = device;
        v.alt = NULL;
        v.there = true;
        kprintf("usbvideo: a camera as /dev/video0: %u sizes, endpoint %02x in %u settings\n", found.frames,
                found.alt[0].endpoint, found.alts);
    }
    return rc;
}

bool usbvideo_gone(uint32_t device) {
    if (!v.there || v.device != device) {
        return false;
    }
    v.there = false; /* the thread stops; a reader's next look answers ENODEV */
    kprintf("usbvideo: the camera was pulled out\n");
    if (v.holder != NULL) {
        chardev_wake(v.holder);
    }
    return true;
}

uint32_t usbvideo_text(char *out, uint32_t room) {
    uint64_t packets = 0, late = 0, failed = 0;
    if (!v.there) {
        return (uint32_t)kfmt_snprintf(out, room, "present: no\n");
    }
    xhci_isoch_counts(v.pipe, &packets, &late, &failed);
    return (uint32_t)kfmt_snprintf(out, room,
                                   "present: yes\nsizes: %u\nrunning: %s\nformat: %u\nwidth: %u\nheight: %u\npacket_bytes: %u\n"
                                   "starts: %llu\npictures: %llu\ndropped: %llu\npackets: %llu\nframes_late: %llu\npackets_failed: %llu\n",
                                   v.cam.frames, v.running ? "yes" : "no", v.setup.format, v.setup.width, v.setup.height,
                                   v.alt != NULL ? v.alt->max_packet : 0u, (unsigned long long)v.starts,
                                   (unsigned long long)v.assembler.pictures, (unsigned long long)v.assembler.dropped,
                                   (unsigned long long)v.packets_done, (unsigned long long)late, (unsigned long long)failed);
}
