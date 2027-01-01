#include "kernel/usbwifi.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/bytes.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/wififrame.h"
#include "core/wifiusb.h"
#include "drivers/xhci.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/usbconfig.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

#define USB_SET_CONFIGURATION 9u
#define QUEUE_BYTES (256u << 10) /* a second of a busy link's transfers, while the holder is slow */
#define OUT_FRAMES 64u           /* the network's frames waiting to go out */
#define OUT_PRIORITY 0u

/* The one adapter. Read and written under the kernel lock: by the usbhid
 * thread (reports), by the watcher (coming and going) and by the holder. */
static struct {
    bool up;
    uint32_t device;
    uint16_t product;
    struct wifiusb_endpoints at;
    int in, out_pipe, messages; /* the pipes: one listened to, two waited for (messages is out's when there is no other) */
    uint8_t *page;         /* a transfer on its way out, where the controller can reach it */
    phys_t page_phys;
    struct file *holder;
    struct wifiusb_queue queue;
    uint8_t *queue_bytes;
    uint64_t sent, received;
    /* the link, once the program has joined a network */
    bool link_up;
    bool serving;            /* the link is an access point's: frames go by station (plan K11.6) */
    struct wififrame_ap ap;
    struct wififrame_link link;
    uint8_t mac[6];
    struct usbwifi_network network;
    struct frame_sink sink;
    uint8_t (*out)[WIFIFRAME_OUT_MAX]; /* OUT_FRAMES transfers waiting, a ring */
    uint32_t out_len[OUT_FRAMES], out_first, out_count;
    uint8_t *out_page;
    phys_t out_page_phys;
    uint64_t frames_out, frames_in, frames_dropped;
} wifi;

static void keep(uint8_t kind, const uint8_t *bytes, uint32_t n) {
    if (wifi.holder == NULL) {
        return; /* what comes for nobody is nobody's */
    }
    (void)wifiusb_queue_put(&wifi.queue, kind, bytes, n);
    chardev_wake(wifi.holder);
}

static void say_it_is_there(void) {
    const uint8_t product[2] = {(uint8_t)wifi.product, (uint8_t)(wifi.product >> 8)};
    keep(WIFIUSB_CAME, product, sizeof product);
}

static void to_the_network(void *ctx, const uint8_t *eth, uint32_t len) {
    (void)ctx;
    bool own = true;
    for (uint32_t i = 0; i < 6u; i++) {
        own = own && eth[6u + i] == wifi.mac[i];
    }
    if (own) {
        return; /* this station's own broadcast, sent back by the access point */
    }
    wifi.frames_in++;
    wifi.sink.frame(wifi.sink.self, eth, len);
}

static int send_a_frame(void *self, const uint8_t *frame, uint32_t len);

/* A frame a station of the access point sent. One for everybody is the
 * network's and the other stations' too; one for another station is only
 * sent on to it (the firmware passes nothing between stations); any other
 * is the network's. */
static void from_a_station(void *ctx, const uint8_t *eth, uint32_t len) {
    bool for_everybody = (eth[0] & 1u) != 0u;
    (void)ctx;
    if (for_everybody || wififrame_ap_station(&wifi.ap, eth) >= 0) {
        (void)send_a_frame(NULL, eth, len);
    }
    if (for_everybody || wififrame_ap_station(&wifi.ap, eth) < 0) {
        wifi.frames_in++;
        wifi.sink.frame(wifi.sink.self, eth, len);
    }
}

/* What a transfer is, its data frames handed on: as a station's link or as an access point's. */
static enum wififrame_kind take_a_transfer(const uint8_t *data, uint32_t length) {
    static uint8_t scratch[WIFIFRAME_ETH_MAX];
    if (wifi.serving) {
        return wififrame_in_ap(&wifi.ap, data, length, scratch, from_a_station, NULL);
    }
    return wififrame_in(data, length, scratch, to_the_network, NULL);
}

void usbwifi_report(void *ctx, uint32_t pipe, const uint8_t *data, uint32_t length) {
    (void)ctx;
    if (!wifi.up || (int)pipe != wifi.in) {
        return;
    }
    wifi.received++;
    if (!wifi.link_up || take_a_transfer(data, length) <= WIFIFRAME_HANDSHAKE) {
        keep(WIFIUSB_BYTES, data, length); /* a message, a station joining, or the key handshake: the program's */
    }
}

/* ── the link: the adapter as the network's device ─────────────────────── */

/* A whole transfer of the program's (a key handshake frame) put in the
 * queue the network's frames go through. */
static int queue_a_transfer(const uint8_t *transfer, uint32_t n) {
    uint32_t at = (wifi.out_first + wifi.out_count) % OUT_FRAMES;
    if (n > WIFIFRAME_OUT_MAX || wifi.out_count == OUT_FRAMES) {
        return KERR_AGAIN;
    }
    memcpy(wifi.out[at], transfer, n);
    wifi.out_len[at] = n;
    wifi.out_count++;
    (void)sched_wake_on(&wifi.out_count, 1);
    return KERR_OK;
}

/* One frame of the network's to send: made into the firmware's transfer
 * and queued for the thread that sends (this may be called from the
 * stack's tick, where nothing may wait for a transfer). */
static int send_a_frame(void *self, const uint8_t *frame, uint32_t len) {
    uint32_t at = (wifi.out_first + wifi.out_count) % OUT_FRAMES, n;
    (void)self;
    if (!wifi.link_up || wifi.out_count == OUT_FRAMES) {
        wifi.frames_dropped++;
        return wifi.link_up ? KERR_AGAIN : KERR_NETUNREACH;
    }
    n = wifi.serving ? wififrame_out_ap(&wifi.ap, frame, len, wifi.out[at], WIFIFRAME_OUT_MAX)
                     : wififrame_out(&wifi.link, frame, len, wifi.out[at], WIFIFRAME_OUT_MAX);
    if (n == 0u) {
        return KERR_INVAL; /* no frame, or for an access point: to nobody who has joined */
    }
    wifi.out_len[at] = n;
    wifi.out_count++;
    (void)sched_wake_on(&wifi.out_count, 1);
    return KERR_OK;
}

/* The thread that sends the network's frames: one transfer at a time, each
 * waited for. Ends never. */
static void send_the_networks_frames(void *arg) {
    (void)arg;
    for (;;) {
        uint32_t moved = 0, n;
        if (wifi.out_count == 0u || !wifi.up) {
            wifi.out_count = wifi.up ? wifi.out_count : 0u;
            (void)sched_wait_on(&wifi.out_count, timer_ns() + 1000000000ull);
            continue;
        }
        n = wifi.out_len[wifi.out_first];
        memcpy(wifi.out_page, wifi.out[wifi.out_first], n);
        wifi.out_first = (wifi.out_first + 1u) % OUT_FRAMES;
        wifi.out_count--;
        if (xhci_bulk(wifi.out_pipe, wifi.out_page_phys, n, &moved) == KERR_OK) {
            wifi.frames_out++;
        } else {
            wifi.frames_dropped++;
        }
    }
}

static void link_down(void) {
    if (!wifi.link_up) {
        return;
    }
    wifi.link_up = false;
    wifi.serving = false;
    wifi.out_count = 0;
    wifi.network.down();
}

/* "The link is up": the adapter carries the network from here. */
static int32_t link_up(const uint8_t *p, uint32_t n) {
    static const struct netdev_port port = {.send = send_a_frame};
    if (n != WIFIUSB_LINK_UP_BYTES || wifi.network.up == NULL || wifi.out == NULL) {
        return KERR_INVAL;
    }
    wifi.link = (struct wififrame_link){.interface = p[1], .station = p[2], .qos = p[3] != 0u};
    memcpy(wifi.mac, p + 4, 6);
    wifi.out_first = wifi.out_count = 0;
    wifi.link_up = true;
    wifi.sink = wifi.network.up(wifi.mac, &port, p[10] != 0u);
    return (int32_t)n;
}

/* "The adapter is an access point": it carries a network of this computer's own from here. */
static int32_t ap_up(const uint8_t *p, uint32_t n) {
    static const struct netdev_port port = {.send = send_a_frame};
    if (n != WIFIUSB_AP_BYTES || wifi.network.serve == NULL || wifi.out == NULL) {
        return KERR_INVAL;
    }
    link_down();
    memset(&wifi.ap, 0, sizeof wifi.ap);
    wifi.ap.interface = p[1], wifi.ap.broadcast = p[2];
    memcpy(wifi.ap.own, p + 3, 6);
    memcpy(wifi.mac, p + 3, 6);
    wifi.out_first = wifi.out_count = 0;
    wifi.link_up = true;
    wifi.serving = true;
    wifi.sink = wifi.network.serve(wifi.mac, &port);
    return (int32_t)n;
}

/* "A station joined", or left: where its frames go. */
static int32_t ap_station(const uint8_t *p, uint32_t n) {
    if (n != WIFIUSB_AP_BYTES || !wifi.serving) {
        return KERR_INVAL;
    }
    if (p[1] == 0u) {
        wififrame_ap_drop(&wifi.ap, p[2]);
        return (int32_t)n;
    }
    return wififrame_ap_put(&wifi.ap, p[2], p + 3) ? (int32_t)n : KERR_NOSPC;
}

/* A write that is no transfer but a word about the link; KERR_NOENT for one that is a transfer. */
static int32_t a_word_about_the_link(const uint8_t *packet, uint32_t n) {
    switch (packet[0]) {
    case WIFIUSB_LINK_UP:
        return link_up(packet, n);
    case WIFIUSB_LINK_DOWN:
        link_down();
        return (int32_t)n;
    case WIFIUSB_AP_UP:
        return ap_up(packet, n);
    case WIFIUSB_AP_STATION:
        return ap_station(packet, n);
    default:
        return KERR_NOENT;
    }
}

/* ── coming and going ──────────────────────────────────────────────────── */

/* The endpoints made ready, then the configuration (the order the xHCI
 * specification gives), then the listened-to pipe started. */
static int open_the_adapter(void) {
    struct xhci_setup set = {0x00u, USB_SET_CONFIGURATION, wifi.at.value, 0, 0};
    int rc;
    wifi.in = xhci_bulk_listen_open_wide(wifi.device, wifi.at.in, wifi.at.packet_in);
    wifi.out_pipe = xhci_bulk_open(wifi.device, wifi.at.out, wifi.at.packet_out, 0);
    wifi.messages = wifi.at.messages != 0u ? xhci_bulk_open(wifi.device, wifi.at.messages, wifi.at.packet_messages, 0)
                                           : wifi.out_pipe;
    if (wifi.in < 0 || wifi.out_pipe < 0 || wifi.messages < 0) {
        return wifi.in < 0 ? wifi.in : wifi.out_pipe < 0 ? wifi.out_pipe : wifi.messages;
    }
    wifi.page = wifi.page != NULL ? wifi.page : xhci_dma_page(&wifi.page_phys); /* kept from one adapter to the next */
    if (wifi.page == NULL) {
        return KERR_NOMEM;
    }
    rc = xhci_control(wifi.device, &set, NULL);
    if (rc == KERR_OK) {
        xhci_interrupt_start(wifi.in);
    }
    return rc;
}

int usbwifi_attach(uint32_t device) {
    struct xhci_device info;
    struct wifiusb_endpoints at;
    uint8_t *buf;
    uint32_t len;
    int rc;
    if (xhci_device_info(device, &info) != KERR_OK || !wifiusb_known(info.vendor, info.product)) {
        return KERR_NOENT;
    }
    buf = kmalloc(USBCONFIG_ROOM);
    len = buf != NULL ? usbconfig_read(device, buf) : 0;
    rc = len != 0u && wifiusb_endpoints(buf, len, &at) ? KERR_OK : KERR_IO;
    kfree(buf);
    if (rc != KERR_OK || wifi.up) {
        return rc != KERR_OK ? rc : KERR_BUSY;
    }
    wifi.device = device, wifi.product = info.product, wifi.at = at;
    rc = open_the_adapter();
    wifi.up = rc == KERR_OK;
    kprintf("usbwifi: device %u is a Wi-Fi adapter (%04x:%04x, in %02x, out %02x, messages %02x)%s\n", device, info.vendor,
            info.product, at.in, at.out, at.messages, rc == KERR_OK ? "" : ": it would not be made ready");
    if (wifi.up) {
        say_it_is_there();
    }
    return rc;
}

int usbwifi_gone(uint32_t device) {
    if (!wifi.up || wifi.device != device) {
        return KERR_NOENT;
    }
    wifi.up = false;
    link_down();
    wifi.in = wifi.out_pipe = wifi.messages = -1;
    keep(WIFIUSB_WENT, NULL, 0);
    kprintf("usbwifi: the Wi-Fi adapter went\n");
    return KERR_OK;
}

/* ── /dev/wifi ─────────────────────────────────────────────────────────── */

static int32_t wifi_open(struct file *f) {
    if (wifi.holder != NULL) {
        return KERR_BUSY;
    }
    if (wifi.queue_bytes == NULL) {
        wifi.queue_bytes = kmalloc(QUEUE_BYTES);
    }
    if (wifi.queue_bytes == NULL) {
        return KERR_NOMEM;
    }
    wifi.holder = f;
    wifiusb_queue_begin(&wifi.queue, wifi.queue_bytes, QUEUE_BYTES); /* what came for nobody is not this holder's */
    if (wifi.up) {
        say_it_is_there();
    }
    return KERR_OK;
}

static void wifi_release(struct file *f) {
    if (wifi.holder == f) {
        wifi.holder = NULL;
        link_down(); /* nobody is left to keep the keys: the network is the wired card's again */
    }
}

/* One whole packet, its kind first. KERR_INVAL for less room than the packet (it stays). */
static int32_t wifi_read(struct file *f, void *buf, uint32_t n) {
    static uint8_t packet[1u + WIFIUSB_TRANSFER_MAX];
    uint32_t next = wifiusb_queue_next(&wifi.queue), got;
    (void)f;
    if (next == 0u) {
        return KERR_AGAIN;
    }
    if (n < next) {
        return KERR_INVAL;
    }
    got = wifiusb_queue_take(&wifi.queue, packet, sizeof packet);
    return uspace_copy_out((virt_t)(uintptr_t)buf, packet, got) == KERR_OK ? (int32_t)got : KERR_FAULT;
}

/* One transfer out: where it goes, then its bytes. */
static int32_t wifi_write(struct file *f, const void *buf, uint32_t n) {
    static uint8_t packet[WIFIUSB_WRITE_MAX];
    uint32_t moved = 0;
    int rc;
    (void)f;
    if (!wifi.up) {
        return KERR_NODEV;
    }
    if (n < 1u || n > WIFIUSB_WRITE_MAX || uspace_copy_in(packet, (virt_t)(uintptr_t)buf, n) != KERR_OK) {
        return n < 1u || n > WIFIUSB_WRITE_MAX ? KERR_INVAL : KERR_FAULT;
    }
    rc = a_word_about_the_link(packet, n);
    if (rc != KERR_NOENT) {
        return rc;
    }
    if (packet[0] != WIFIUSB_TO_DATA && packet[0] != WIFIUSB_TO_MESSAGES) {
        return KERR_INVAL;
    }
    if (n < 2u) {
        return KERR_INVAL;
    }
    if (wifi.link_up && packet[0] == WIFIUSB_TO_DATA) {
        return queue_a_transfer(packet + 1, n - 1u) == KERR_OK ? (int32_t)n : KERR_AGAIN; /* one sender on that endpoint */
    }
    memcpy(wifi.page, packet + 1, n - 1u);
    rc = xhci_bulk(packet[0] == WIFIUSB_TO_MESSAGES ? wifi.messages : wifi.out_pipe, wifi.page_phys, n - 1u, &moved);
    wifi.sent += rc == KERR_OK ? 1u : 0u;
    return rc != KERR_OK ? rc : moved != n - 1u ? KERR_IO : (int32_t)n;
}

static uint32_t wifi_poll(struct file *f) {
    (void)f;
    return wifiusb_queue_next(&wifi.queue) != 0u ? EPOLLIN : 0u;
}

static const struct file_ops wifi_ops = {
    .open = wifi_open,
    .release = wifi_release,
    .read = wifi_read,
    .write = wifi_write,
    .poll = wifi_poll,
};

int usbwifi_install_with(const struct device_owner *owner, const struct usbwifi_network *network) {
    const struct chardev node = {.path = USBWIFI_PATH, .ops = &wifi_ops, .owner = *owner, .major = 240u, .minor = 43u};
    wifi.in = wifi.out_pipe = wifi.messages = -1;
    wifi.network = *network;
    wifi.out = kmalloc(OUT_FRAMES * WIFIFRAME_OUT_MAX);
    wifi.out_page = xhci_dma_page(&wifi.out_page_phys);
    if (wifi.out == NULL || wifi.out_page == NULL ||
        sched_start_kernel_thread("wifiout", send_the_networks_frames, NULL, OUT_PRIORITY) != KERR_OK) {
        wifi.out = NULL; /* no link then: the device still serves a program */
    }
    return chardev_register(&node);
}

uint32_t usbwifi_text(char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room,
                                   "present: %s\ndevice: %u\nproduct: %04x\nheld: %s\nsent: %llu\nreceived: %llu\nwaiting: %u\nlost: %llu\n"
                                   "link: %s\nframes_out: %llu\nframes_in: %llu\nframes_dropped: %llu\n",
                                   wifi.up ? "yes" : "no", wifi.device, wifi.product, wifi.holder != NULL ? "yes" : "no",
                                   (unsigned long long)wifi.sent, (unsigned long long)wifi.received, wifi.queue.packets,
                                   (unsigned long long)wifi.queue.lost, wifi.serving ? "access point" : (wifi.link_up ? "up" : "down"),
                                   (unsigned long long)wifi.frames_out, (unsigned long long)wifi.frames_in,
                                   (unsigned long long)wifi.frames_dropped);
}
