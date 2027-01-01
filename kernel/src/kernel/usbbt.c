#include "kernel/usbbt.h"

#include <stddef.h>

#include "core/bytes.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/hcistream.h"
#include "core/usbdesc.h"
#include "drivers/xhci.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/usbconfig.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

#define USB_SET_CONFIGURATION 9u
#define HCI_COMMAND_REQUEST_TYPE 0x20u /* host to device, class, to the device: how a command is sent (Vol 4 Part B, 2.2) */
#define WRITE_MAX (1u + HCI_DATA_MAX)

/* The one dongle. Read and written under the kernel lock: by the usbhid
 * thread (reports), by the watcher (coming and going) and by the holder. */
static struct {
    bool up;
    uint32_t device;
    struct usbdesc_bluetooth at;
    int events, in, out;           /* the pipes: two listened to, one waited for */
    uint8_t *page;                 /* a packet on its way out, where the controller can reach it */
    phys_t page_phys;
    struct file *holder;
    bool left_unsaid; /* the dongle went while this holder had it, and the holder has not been told */
    struct hci_stream from_events, from_data;
    struct hci_queue queue;
    uint64_t commands, sent, events_in, data_in;
} bt;

/* ── from the dongle ───────────────────────────────────────────────────── */

static void keep_the_packet(void *ctx, uint8_t kind, const uint8_t *bytes, uint32_t n) {
    (void)ctx;
    if (!hci_queue_put(&bt.queue, kind, bytes, n)) {
        return;
    }
    bt.events_in += kind == HCI_EVENT ? 1u : 0u;
    bt.data_in += kind == HCI_DATA ? 1u : 0u;
    if (bt.holder != NULL) {
        chardev_wake(bt.holder);
    }
}

void usbbt_report(void *ctx, uint32_t pipe, const uint8_t *data, uint32_t length) {
    (void)ctx;
    if (!bt.up) {
        return;
    }
    if ((int)pipe == bt.events) {
        hci_stream_feed(&bt.from_events, data, length, xhci_listen_asks(bt.events), keep_the_packet, NULL);
    } else if ((int)pipe == bt.in) {
        hci_stream_feed(&bt.from_data, data, length, xhci_listen_asks(bt.in), keep_the_packet, NULL);
    }
}

/* ── coming and going ──────────────────────────────────────────────────── */

/* The endpoints made ready, then the configuration (the order the xHCI
 * specification gives), then the two listened-to pipes started. */
static int open_the_dongle(void) {
    struct xhci_setup set = {0x00u, USB_SET_CONFIGURATION, bt.at.value, 0, 0};
    int rc;
    bt.events = xhci_interrupt_open(bt.device, bt.at.events, bt.at.packet_events, bt.at.events_interval);
    bt.in = xhci_bulk_listen_open(bt.device, bt.at.in, bt.at.packet_in);
    bt.out = xhci_bulk_open(bt.device, bt.at.out, bt.at.packet_out, 0);
    if (bt.events < 0 || bt.in < 0 || bt.out < 0) {
        return bt.events < 0 ? bt.events : bt.in < 0 ? bt.in : bt.out;
    }
    bt.page = bt.page != NULL ? bt.page : xhci_dma_page(&bt.page_phys); /* kept from one dongle to the next */
    if (bt.page == NULL) {
        return KERR_NOMEM;
    }
    rc = xhci_control(bt.device, &set, NULL);
    if (rc == KERR_OK) {
        xhci_interrupt_start(bt.events);
        xhci_interrupt_start(bt.in);
    }
    return rc;
}

int usbbt_attach(uint32_t device) {
    struct usbdesc_bluetooth at;
    uint8_t *buf = kmalloc(USBCONFIG_ROOM);
    uint32_t len = buf != NULL ? usbconfig_read(device, buf) : 0;
    int rc = len != 0u && usbdesc_bluetooth(buf, len, &at) == KERR_OK ? KERR_OK : KERR_NOENT;
    kfree(buf);
    if (rc != KERR_OK || bt.up) {
        return rc != KERR_OK ? rc : KERR_BUSY;
    }
    bt.device = device, bt.at = at;
    hci_stream_begin(&bt.from_events, HCI_EVENT);
    hci_stream_begin(&bt.from_data, HCI_DATA);
    hci_queue_begin(&bt.queue);
    rc = open_the_dongle();
    bt.up = rc == KERR_OK;
    kprintf("usbbt: device %u is a Bluetooth controller (events %02x, data in %02x, out %02x)%s\n", device, at.events, at.in,
            at.out, rc == KERR_OK ? "" : ": it would not be made ready");
    return rc;
}

int usbbt_gone(uint32_t device) {
    if (!bt.up || bt.device != device) {
        return KERR_NOENT;
    }
    bt.up = false;
    bt.events = bt.in = bt.out = -1;
    if (bt.holder != NULL) {
        bt.left_unsaid = true;
        hci_queue_begin(&bt.queue); /* what it sent before it went is no answer to anything asked of the next */
        chardev_wake(bt.holder);    /* its next read says the dongle is gone */
    }
    kprintf("usbbt: the Bluetooth controller was pulled out\n");
    return KERR_OK;
}

/* ── /dev/bluetooth ────────────────────────────────────────────────────── */

static int32_t bt_open(struct file *f) {
    if (bt.holder != NULL) {
        return KERR_BUSY;
    }
    bt.holder = f;
    bt.left_unsaid = false;
    hci_queue_begin(&bt.queue); /* what came for nobody is not this holder's */
    return KERR_OK;
}

static void bt_release(struct file *f) {
    if (bt.holder == f) {
        bt.holder = NULL;
    }
}

/* One whole packet, its kind first. KERR_INVAL for less room than the packet (it stays). */
static int32_t bt_read(struct file *f, void *buf, uint32_t n) {
    static uint8_t packet[WRITE_MAX];
    uint32_t next = hci_queue_next(&bt.queue), got;
    (void)f;
    /* **Said once, whatever came since.** A dongle that went and came back while its holder was not
     * reading (frozen through a hibernation, 2027-01-01) is another dongle to the holder: it has lost its
     * patch and its connections, and a holder that was never told went on speaking to the old one. */
    if (bt.left_unsaid) {
        bt.left_unsaid = false;
        return KERR_NODEV;
    }
    if (next == 0u) {
        return bt.up ? KERR_AGAIN : KERR_NODEV;
    }
    if (n < next) {
        return KERR_INVAL;
    }
    got = hci_queue_take(&bt.queue, packet, sizeof packet);
    return uspace_copy_out((virt_t)(uintptr_t)buf, packet, got) == KERR_OK ? (int32_t)got : KERR_FAULT;
}

/* A command to the dongle: a control transfer to the device, the packet as its data. */
static int send_a_command(uint8_t *packet, uint32_t n) {
    struct xhci_setup setup = {HCI_COMMAND_REQUEST_TYPE, 0, 0, bt.at.interface, (uint16_t)n};
    int rc = xhci_control(bt.device, &setup, packet);
    bt.commands += rc == KERR_OK ? 1u : 0u;
    return rc;
}

/* Data to the dongle: one transfer on the bulk OUT endpoint, from the page the controller can reach. */
static int send_data(const uint8_t *packet, uint32_t n) {
    uint32_t moved = 0;
    int rc;
    memcpy(bt.page, packet, n);
    rc = xhci_bulk(bt.out, bt.page_phys, n, &moved);
    bt.sent += rc == KERR_OK ? 1u : 0u;
    return rc == KERR_OK && moved != n ? KERR_IO : rc;
}

/* One whole packet, its kind first: a command or data, exactly as long as its header says. */
static int32_t bt_write(struct file *f, const void *buf, uint32_t n) {
    static uint8_t packet[WRITE_MAX];
    int rc;
    (void)f;
    if (!bt.up) {
        return KERR_NODEV;
    }
    if (n < 2u || n > WRITE_MAX || uspace_copy_in(packet, (virt_t)(uintptr_t)buf, n) != KERR_OK) {
        return n < 2u || n > WRITE_MAX ? KERR_INVAL : KERR_FAULT;
    }
    if ((packet[0] != HCI_COMMAND && packet[0] != HCI_DATA) || hci_packet_length(packet[0], packet + 1, n - 1u) != n - 1u) {
        return KERR_INVAL;
    }
    rc = packet[0] == HCI_COMMAND ? send_a_command(packet + 1, n - 1u) : send_data(packet + 1, n - 1u);
    return rc == KERR_OK ? (int32_t)n : rc;
}

static uint32_t bt_poll(struct file *f) {
    (void)f;
    return hci_queue_next(&bt.queue) != 0u || !bt.up || bt.left_unsaid ? EPOLLIN : 0u;
}

static const struct file_ops bt_ops = {
    .open = bt_open,
    .release = bt_release,
    .read = bt_read,
    .write = bt_write,
    .poll = bt_poll,
};

int usbbt_install(const struct device_owner *owner) {
    const struct chardev node = {.path = USBBT_PATH, .ops = &bt_ops, .owner = *owner, .major = 240u, .minor = 41u};
    bt.events = bt.in = bt.out = -1;
    return chardev_register(&node);
}

uint32_t usbbt_text(char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room,
                                   "present: %s\ndevice: %u\nheld: %s\ncommands: %llu\ndata_out: %llu\nevents: %llu\ndata_in: %llu\n"
                                   "waiting: %u\nlost: %u\ntransfers_dropped: %u\n",
                                   bt.up ? "yes" : "no", bt.device, bt.holder != NULL ? "yes" : "no",
                                   (unsigned long long)bt.commands, (unsigned long long)bt.sent, (unsigned long long)bt.events_in,
                                   (unsigned long long)bt.data_in, bt.queue.packets, bt.queue.lost,
                                   bt.from_events.dropped + bt.from_data.dropped);
}
