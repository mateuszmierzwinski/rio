#include "kernel/usbwifi.h"

#include <stddef.h>

#include "core/bytes.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/wifiusb.h"
#include "drivers/xhci.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/usbconfig.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

#define USB_SET_CONFIGURATION 9u
#define QUEUE_BYTES (256u << 10) /* a second of a busy link's transfers, while the holder is slow */

/* The one adapter. Read and written under the kernel lock: by the usbhid
 * thread (reports), by the watcher (coming and going) and by the holder. */
static struct {
    bool up;
    uint32_t device;
    uint16_t product;
    struct wifiusb_endpoints at;
    int in, out, messages; /* the pipes: one listened to, two waited for (messages is out's when there is no other) */
    uint8_t *page;         /* a transfer on its way out, where the controller can reach it */
    phys_t page_phys;
    struct file *holder;
    struct wifiusb_queue queue;
    uint8_t *queue_bytes;
    uint64_t sent, received;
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

void usbwifi_report(void *ctx, uint32_t pipe, const uint8_t *data, uint32_t length) {
    (void)ctx;
    if (wifi.up && (int)pipe == wifi.in) {
        wifi.received++;
        keep(WIFIUSB_BYTES, data, length);
    }
}

/* ── coming and going ──────────────────────────────────────────────────── */

/* The endpoints made ready, then the configuration (the order the xHCI
 * specification gives), then the listened-to pipe started. */
static int open_the_adapter(void) {
    struct xhci_setup set = {0x00u, USB_SET_CONFIGURATION, wifi.at.value, 0, 0};
    int rc;
    wifi.in = xhci_bulk_listen_open_wide(wifi.device, wifi.at.in, wifi.at.packet_in);
    wifi.out = xhci_bulk_open(wifi.device, wifi.at.out, wifi.at.packet_out, 0);
    wifi.messages = wifi.at.messages != 0u ? xhci_bulk_open(wifi.device, wifi.at.messages, wifi.at.packet_messages, 0)
                                           : wifi.out;
    if (wifi.in < 0 || wifi.out < 0 || wifi.messages < 0) {
        return wifi.in < 0 ? wifi.in : wifi.out < 0 ? wifi.out : wifi.messages;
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
    wifi.in = wifi.out = wifi.messages = -1;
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
    if (n < 2u || n > WIFIUSB_WRITE_MAX || uspace_copy_in(packet, (virt_t)(uintptr_t)buf, n) != KERR_OK) {
        return n < 2u || n > WIFIUSB_WRITE_MAX ? KERR_INVAL : KERR_FAULT;
    }
    if (packet[0] != WIFIUSB_TO_DATA && packet[0] != WIFIUSB_TO_MESSAGES) {
        return KERR_INVAL;
    }
    memcpy(wifi.page, packet + 1, n - 1u);
    rc = xhci_bulk(packet[0] == WIFIUSB_TO_MESSAGES ? wifi.messages : wifi.out, wifi.page_phys, n - 1u, &moved);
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

int usbwifi_install(const struct device_owner *owner) {
    const struct chardev node = {.path = USBWIFI_PATH, .ops = &wifi_ops, .owner = *owner, .major = 240u, .minor = 43u};
    wifi.in = wifi.out = wifi.messages = -1;
    return chardev_register(&node);
}

uint32_t usbwifi_text(char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room,
                                   "present: %s\ndevice: %u\nproduct: %04x\nheld: %s\nsent: %llu\nreceived: %llu\nwaiting: %u\nlost: %llu\n",
                                   wifi.up ? "yes" : "no", wifi.device, wifi.product, wifi.holder != NULL ? "yes" : "no",
                                   (unsigned long long)wifi.sent, (unsigned long long)wifi.received, wifi.queue.packets,
                                   (unsigned long long)wifi.queue.lost);
}
