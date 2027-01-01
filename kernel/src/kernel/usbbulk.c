#include "kernel/usbbulk.h"

#include <stddef.h>

#include "core/bytes.h"
#include "core/errno.h"
#include "core/usbraw.h"
#include "drivers/xhci.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/usbconfig.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

#define USB_SET_CONFIGURATION 9u
#define DEVICES_KNOWN 16u /* the controller keeps as many (XHCI_DEVICES) */
#define INTERFACES 4u     /* of one device: a phone's files, its debugger, and two to spare */

/* A device a program may hold, and what it opens on it. */
struct known {
    bool may;
    uint16_t vendor, product;
    uint32_t interfaces;
    struct usbraw_bulk_interface at[INTERFACES];
};

/* A device whose bulk endpoints are open: the controller's two pipes. */
struct opened {
    bool up;
    uint8_t device;
    int out, in;
};

/* Read and written under the kernel lock by the holder and the watcher. A
 * transfer's wait lets that lock go: `busy` keeps a second request out
 * meanwhile (there is one holder, but it may have two threads). */
static struct {
    struct file *holder;
    struct known known[DEVICES_KNOWN];
    struct opened at[USBBULK_DEVICES];
    uint8_t *data; /* one run for every transfer, asked for once */
    phys_t data_phys;
    uint8_t answer[USBRAW_BULK_ANSWER_MAX];
    uint32_t answer_bytes;
    bool busy;
    uint64_t controls, sent, taken, failed;
} bulk;

static void answer_with(uint8_t kind, uint8_t device, int rc, const uint8_t *data, uint32_t n) {
    bulk.answer[0] = kind;
    bulk.answer[1] = device;
    bulk.answer[2] = (uint8_t)(rc < 0 ? -rc : rc);
    if (n != 0u) {
        memcpy(bulk.answer + USBRAW_HEAD, data, n);
    }
    bulk.answer_bytes = USBRAW_HEAD + n;
    bulk.failed += rc != KERR_OK ? 1u : 0u;
}

static bool may_hold(uint32_t device) {
    return device < DEVICES_KNOWN && bulk.known[device].may;
}

void usbbulk_came(uint32_t device) {
    struct xhci_device info;
    uint8_t *config = kmalloc(USBCONFIG_ROOM);
    uint32_t len = config != NULL && xhci_device_info(device, &info) == KERR_OK ? usbconfig_read(device, config) : 0u;
    if (device < DEVICES_KNOWN && len >= 9u && usbraw_may_hold_in_bulk(info.device_class, config, len)) {
        struct known *k = &bulk.known[device];
        *k = (struct known){.may = true, .vendor = info.vendor, .product = info.product};
        k->interfaces = usbraw_bulk_interfaces(config, len, k->at, INTERFACES);
    }
    kfree(config);
}

int usbbulk_gone(uint32_t device) {
    bool known = may_hold(device);
    for (uint32_t i = 0; i < USBBULK_DEVICES; i++) {
        if (bulk.at[i].up && bulk.at[i].device == device) {
            bulk.at[i] = (struct opened){0}; /* the controller let the pipes go with the device */
        }
    }
    if (known) {
        bulk.known[device] = (struct known){0};
    }
    return known ? KERR_OK : KERR_NOENT;
}

/* ── what is written ───────────────────────────────────────────────────── */

static struct opened *opened_of(uint8_t device) {
    for (uint32_t i = 0; i < USBBULK_DEVICES; i++) {
        if (bulk.at[i].up && bulk.at[i].device == device) {
            return &bulk.at[i];
        }
    }
    return NULL;
}

static struct opened *a_free_place(void) {
    for (uint32_t i = 0; i < USBBULK_DEVICES; i++) {
        if (!bulk.at[i].up) {
            return &bulk.at[i];
        }
    }
    return NULL;
}

static int make_a_control_request(const uint8_t *bytes, uint32_t n) {
    static uint8_t data[USBRAW_DATA_MAX];
    struct usbraw_control c;
    struct xhci_setup setup;
    int rc = usbraw_parse_control(bytes, n, &c);
    if (rc != KERR_OK || !may_hold(c.device)) {
        return rc != KERR_OK ? rc : KERR_PERM;
    }
    if (c.data != NULL) {
        memcpy(data, c.data, c.length);
    }
    setup = (struct xhci_setup){c.type, c.request, c.value, c.index, c.length};
    rc = xhci_control(c.device, &setup, c.length != 0u ? data : NULL);
    bulk.controls++;
    answer_with(USBRAW_ANSWER, c.device, rc, data, rc == KERR_OK && (c.type & 0x80u) != 0u ? c.length : 0u);
    return KERR_OK;
}

/* The two endpoints made ready and the device configured, in the order the
 * xHCI specification gives. A device opened already is left as it is. */
static int open_the_endpoints(const struct usbraw_bulk_open *o) {
    struct xhci_setup set = {0x00u, USB_SET_CONFIGURATION, o->configuration, 0, 0};
    struct opened *place = opened_of(o->device) != NULL ? NULL : a_free_place();
    int out, in;
    if (opened_of(o->device) != NULL) {
        return KERR_OK;
    }
    if (place == NULL || (bulk.data == NULL && (bulk.data = xhci_dma_run(&bulk.data_phys)) == NULL)) {
        return place == NULL ? KERR_BUSY : KERR_NOMEM;
    }
    out = xhci_bulk_open(o->device, o->out, o->packet_out, 0);
    in = out >= 0 ? xhci_bulk_open(o->device, o->in, o->packet_in, 0) : out;
    if (in < 0) {
        return in;
    }
    *place = (struct opened){true, o->device, out, in};
    return xhci_control(o->device, &set, NULL);
}

static int open_a_device(const uint8_t *bytes, uint32_t n) {
    struct usbraw_bulk_open o;
    int rc = usbraw_parse_bulk_open(bytes, n, &o);
    if (rc != KERR_OK || !may_hold(o.device)) {
        return rc != KERR_OK ? rc : KERR_PERM;
    }
    answer_with(USBRAW_BULK_OPEN, o.device, open_the_endpoints(&o), NULL, 0);
    return KERR_OK;
}

/* One transfer, waited for with the kernel lock let go: the device may be
 * pulled out meanwhile, so nothing of `at` is read after the wait. */
static int move(int pipe, uint32_t length, uint32_t *moved) {
    int rc;
    bulk.busy = true;
    rc = xhci_bulk(pipe, bulk.data_phys, length, moved);
    bulk.busy = false;
    return rc;
}

static int send_to_a_device(const uint8_t *bytes, uint32_t n) {
    struct usbraw_bulk_move m;
    const struct opened *at;
    uint32_t moved = 0;
    uint8_t count[4];
    int rc = usbraw_parse_bulk_out(bytes, n, &m);
    at = rc == KERR_OK ? opened_of(m.device) : NULL;
    if (at == NULL) {
        return rc != KERR_OK ? rc : KERR_NODEV;
    }
    memcpy(bulk.data, m.data, m.length);
    rc = move(at->out, m.length, &moved);
    bulk.sent += moved;
    count[0] = (uint8_t)moved, count[1] = (uint8_t)(moved >> 8), count[2] = (uint8_t)(moved >> 16), count[3] = 0;
    answer_with(USBRAW_BULK_OUT, m.device, rc, count, sizeof count);
    return KERR_OK;
}

static int take_from_a_device(const uint8_t *bytes, uint32_t n) {
    struct usbraw_bulk_move m;
    const struct opened *at;
    uint32_t moved = 0;
    int rc = usbraw_parse_bulk_in(bytes, n, &m);
    at = rc == KERR_OK ? opened_of(m.device) : NULL;
    if (at == NULL) {
        return rc != KERR_OK ? rc : KERR_NODEV;
    }
    rc = move(at->in, m.length, &moved);
    moved = moved <= m.length ? moved : m.length;
    bulk.taken += moved;
    answer_with(USBRAW_BULK_IN, m.device, rc, bulk.data, rc == KERR_OK ? moved : 0u);
    return KERR_OK;
}

/* ── /dev/usbbulk ──────────────────────────────────────────────────────── */

static int32_t bulk_open(struct file *f) {
    if (bulk.holder != NULL) {
        return KERR_BUSY;
    }
    bulk.holder = f;
    bulk.answer_bytes = 0;
    return KERR_OK;
}

static void bulk_release(struct file *f) {
    if (bulk.holder == f) {
        bulk.holder = NULL;
    }
}

static int32_t bulk_read(struct file *f, void *buf, uint32_t n) {
    uint32_t got = bulk.answer_bytes;
    (void)f;
    if (got == 0u || bulk.busy) {
        return KERR_AGAIN;
    }
    if (n < got) {
        return KERR_INVAL;
    }
    bulk.answer_bytes = 0;
    return uspace_copy_out((virt_t)(uintptr_t)buf, bulk.answer, got) == KERR_OK ? (int32_t)got : KERR_FAULT;
}

/* The request in `request`, made; KERR_OK when it was answered. */
static int make(const uint8_t *request, uint32_t n) {
    switch (request[0]) {
        case USBRAW_CONTROL: return make_a_control_request(request, n);
        case USBRAW_BULK_OPEN: return open_a_device(request, n);
        case USBRAW_BULK_OUT: return send_to_a_device(request, n);
        case USBRAW_BULK_IN: return take_from_a_device(request, n);
        default: return KERR_INVAL;
    }
}

static int32_t bulk_write(struct file *f, const void *buf, uint32_t n) {
    static uint8_t request[2u + USBRAW_BULK_MAX];
    int rc;
    (void)f;
    if (n == 0u || n > sizeof request || bulk.busy) {
        return bulk.busy ? KERR_BUSY : KERR_INVAL;
    }
    if (uspace_copy_in(request, (virt_t)(uintptr_t)buf, n) != KERR_OK) {
        return KERR_FAULT;
    }
    bulk.answer_bytes = 0; /* an answer nobody read is the last request's, not this one's */
    rc = make(request, n);
    return rc == KERR_OK ? (int32_t)n : rc;
}

static uint32_t bulk_poll(struct file *f) {
    (void)f;
    return bulk.answer_bytes != 0u && !bulk.busy ? EPOLLIN : 0u;
}

static const struct file_ops bulk_ops = {
    .open = bulk_open,
    .release = bulk_release,
    .read = bulk_read,
    .write = bulk_write,
    .poll = bulk_poll,
};

int usbbulk_install(const struct device_owner *owner) {
    const struct chardev node = {.path = USBBULK_PATH, .ops = &bulk_ops, .owner = *owner, .major = 240u, .minor = 43u};
    return chardev_register(&node);
}

/* One interface of a device a program may hold, as a line of /proc/usbbulk. */
static uint32_t interface_line(char *out, uint32_t room, uint32_t device, const struct known *k, const struct usbraw_bulk_interface *i) {
    return (uint32_t)kfmt_snprintf(out, room, "device %u %04x:%04x interface %u class %02x %02x %02x configuration %u out %02x %u in %02x %u\n",
                                   device, k->vendor, k->product, i->number, i->class, i->subclass, i->protocol, i->configuration,
                                   i->out, i->packet_out, i->in, i->packet_in);
}

uint32_t usbbulk_text(char *out, uint32_t room) {
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "held: %s\ncontrols: %llu\nsent_bytes: %llu\ntaken_bytes: %llu\nfailed: %llu\n",
                                          bulk.holder != NULL ? "yes" : "no", (unsigned long long)bulk.controls,
                                          (unsigned long long)bulk.sent, (unsigned long long)bulk.taken,
                                          (unsigned long long)bulk.failed);
    for (uint32_t device = 0; device < DEVICES_KNOWN; device++) {
        const struct known *k = &bulk.known[device];
        for (uint32_t i = 0; k->may && i < k->interfaces && at + 112u < room; i++) {
            at += interface_line(out + at, room - at, device, k, &k->at[i]);
        }
    }
    return at < room ? at : room;
}
