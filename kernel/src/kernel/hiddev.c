/* hiddev — see hiddev.h. */
#include "kernel/hiddev.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/hidinput.h"
#include "core/usbdesc.h"
#include "core/usblist.h"
#include "drivers/xhci.h"
#include "kernel/chardev.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"

#define HID_POLL_NS 8000000ull /* 8 ms: a boot device's period is 8 to 10 ms */
#define CONFIG_ROOM 4096u      /* a configuration descriptor's bytes kept; more is cut (a webcam's is over 2,000) */
#define HID_MINOR 24u

#define REQUEST_OUT_CLASS_INTERFACE 0x21u
#define HID_SET_IDLE 0x0au
#define HID_SET_PROTOCOL 0x0bu
#define HID_PROTOCOL_BOOT 0u
#define USB_SET_CONFIGURATION 9u

/* What arrives on an interrupt endpoint, by its handle. */
struct hid_pipe {
    uint8_t protocol; /* enum usbdesc_boot; 0: not ours or not in the boot protocol */
    uint32_t device;
    struct hidinput_keyboard *keyboard;
};

static struct {
    struct hid_pipe pipe[XHCI_PIPES];
    struct hidinput_queue queue;
    struct file *holder;
    xhci_report_fn others; /* who has the reports of pipes that are no keyboard's or mouse's */
    uint32_t devices;
    uint64_t reports;
    bool log;
    bool installed;  /* /dev/hid and the thread exist */
    bool restarting; /* the devices are being found again: the thread keeps off the controller */
} hid;

/* ── finding and starting the devices ──────────────────────────────────── */

/* The configuration descriptor, whole up to CONFIG_ROOM: its first 9 bytes
 * say how long it is, then it is read again at that length. */
static int read_config(uint32_t device, uint8_t *buf, uint32_t *len) {
    struct xhci_setup get = {0x80u, 6u, 0x0200u, 0, 9u};
    uint32_t total;
    int rc = xhci_control(device, &get, buf);
    if (rc != KERR_OK) {
        return rc;
    }
    total = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8);
    total = total < 9u ? 9u : (total > CONFIG_ROOM ? CONFIG_ROOM : total);
    get.length = (uint16_t)total;
    *len = total;
    return xhci_control(device, &get, buf);
}

/* Configures the interrupt endpoint of each boot interface: what each handle
 * will carry, recorded. A protocol stays 0 until the interface agrees to it. */
static void open_pipes(uint32_t device, const struct usbdesc_config *c, int32_t *handle) {
    for (uint32_t i = 0; i < c->hid_count; i++) {
        const struct usbdesc_hid *h = &c->hid[i];
        handle[i] = xhci_interrupt_open(device, h->endpoint, h->max_packet, h->interval);
        if (handle[i] < 0 || handle[i] >= (int32_t)XHCI_PIPES) {
            kprintf("usbhid: device %u interface %u: no endpoint (rc %d)\n", device, h->interface,
                    handle[i]);
            handle[i] = -1;
        }
    }
}

/* SET_PROTOCOL boot, and for a keyboard SET_IDLE 0 (report on change only),
 * which a device may refuse without harm. */
static int set_boot_protocol(uint32_t device, const struct usbdesc_hid *h) {
    const struct xhci_setup boot = {REQUEST_OUT_CLASS_INTERFACE, HID_SET_PROTOCOL, HID_PROTOCOL_BOOT,
                                    h->interface, 0};
    const struct xhci_setup idle = {REQUEST_OUT_CLASS_INTERFACE, HID_SET_IDLE, 0, h->interface, 0};
    int rc = xhci_control(device, &boot, NULL);
    if (rc == KERR_OK && h->protocol == USBDESC_KEYBOARD) {
        (void)xhci_control(device, &idle, NULL);
    }
    return rc;
}

static void take_interface(uint32_t device, const struct usbdesc_hid *h, int32_t handle) {
    struct hid_pipe *p = &hid.pipe[handle];
    if (set_boot_protocol(device, h) != KERR_OK) {
        kprintf("usbhid: device %u interface %u refused the boot protocol\n", device, h->interface);
        return;
    }
    p->keyboard = h->protocol == USBDESC_KEYBOARD ? kzalloc(sizeof *p->keyboard) : NULL;
    if (h->protocol == USBDESC_KEYBOARD && p->keyboard == NULL) {
        return;
    }
    p->device = device;
    p->protocol = h->protocol;
    kprintf("usbhid: device %u interface %u: a boot %s, endpoint %02x, %u bytes every %u\n",
            device, h->interface, h->protocol == USBDESC_KEYBOARD ? "keyboard" : "mouse",
            h->endpoint, h->max_packet, h->interval);
}

/* One device: its boot interfaces' endpoints, then the configuration, then
 * the protocol (the controller's endpoints before SET_CONFIGURATION, as the
 * xHCI specification orders it). */
static void take_device(uint32_t device, uint8_t *buf) {
    struct usbdesc_config c;
    int32_t handle[USBDESC_HID_MAX];
    uint32_t len = 0;
    struct xhci_setup set = {0x00u, USB_SET_CONFIGURATION, 0, 0, 0};
    if (read_config(device, buf, &len) != KERR_OK || usbdesc_parse(buf, len, &c) != KERR_OK ||
        c.hid_count == 0) {
        return;
    }
    open_pipes(device, &c, handle);
    set.value = c.value;
    if (xhci_control(device, &set, NULL) != KERR_OK) {
        kprintf("usbhid: device %u would not take configuration %u\n", device, c.value);
        return;
    }
    for (uint32_t i = 0; i < c.hid_count; i++) {
        if (handle[i] >= 0) {
            take_interface(device, &c.hid[i], handle[i]);
            xhci_interrupt_start(handle[i]); /* one plugged in while the poll runs: its reports from now */
        }
    }
    hid.devices++;
}

/* ── the thread ────────────────────────────────────────────────────────── */

static void on_report(void *ctx, uint32_t pipe, const uint8_t *data, uint32_t length) {
    const struct hid_pipe *p = pipe < XHCI_PIPES ? &hid.pipe[pipe] : NULL;
    (void)ctx;
    if (p == NULL || p->protocol == 0) {
        if (hid.others != NULL) {
            hid.others(NULL, pipe, data, length); /* not a keyboard's or a mouse's: another driver's pipe */
        }
        return;
    }
    hid.reports++;
    if (p->protocol == USBDESC_KEYBOARD) {
        (void)hidinput_keyboard(p->keyboard, p->device, data, length, &hid.queue);
    } else {
        (void)hidinput_mouse(p->device, data, length, &hid.queue);
    }
}

/* `minikern.hidlog` with nobody holding /dev/hid: each record, printed. */
static void print_records(void) {
    struct hidinput_record r;
    while (hidinput_take(&hid.queue, &r)) {
        if (r.kind == HIDINPUT_KEY) {
            kprintf("usbhid: device %u key %04x %s\n", r.device, r.keysym, r.down != 0 ? "down" : "up");
        } else {
            kprintf("usbhid: device %u pointer %d %d buttons %u wheel %d\n", r.device, r.dx, r.dy,
                    r.buttons, r.wheel);
        }
    }
}

/* The usbhid thread: a look at the controller's events every 8 ms, the
 * holder told when records came. Ends never. */
static void serve(void *arg) {
    (void)arg;
    for (;;) {
        if (!hid.restarting && xhci_poll(on_report, NULL) != 0 && hid.holder != NULL) {
            chardev_wake(hid.holder);
        }
        if (hid.log && hid.holder == NULL) {
            print_records();
        }
        (void)sched_sleep_until(timer_ns() + HID_POLL_NS);
    }
}

void hiddev_other_reports(xhci_report_fn fn) {
    hid.others = fn;
}

/* ── /dev/hid ──────────────────────────────────────────────────────────── */

static int32_t hid_open(struct file *f) {
    if (hid.holder != NULL) {
        return KERR_BUSY;
    }
    hid.holder = f;
    return KERR_OK;
}

static void hid_release(struct file *f) {
    if (hid.holder == f) {
        hid.holder = NULL;
    }
}

/* Whole records, as many as fit; KERR_AGAIN when there are none. */
static int32_t hid_read(struct file *f, void *buf, uint32_t n) {
    struct hidinput_record r;
    uint32_t given = 0;
    (void)f;
    if (n < sizeof r) {
        return KERR_INVAL;
    }
    while (n - given >= sizeof r && hidinput_take(&hid.queue, &r)) {
        if (uspace_copy_out((virt_t)(uintptr_t)buf + given, &r, sizeof r) != KERR_OK) {
            return given != 0 ? (int32_t)given : KERR_FAULT;
        }
        given += (uint32_t)sizeof r;
    }
    return given != 0 ? (int32_t)given : KERR_AGAIN;
}

static uint32_t hid_poll(struct file *f) {
    (void)f;
    return hid.queue.count != 0 ? EPOLLIN : 0u;
}

static const struct file_ops hid_ops = {
    .open = hid_open,
    .release = hid_release,
    .read = hid_read,
    .poll = hid_poll,
};

/* The configuration asked for up to three times, the third after a tenth of a second: a webcam
 * (Logitech C922) babbles at this request one boot in two, sometimes twice running, and answers
 * once it has been left alone a moment. Why it babbles is not known. */
#define CONFIG_SECOND_THOUGHT_NS 100000000ull

static bool config_read_patiently(uint32_t device, uint8_t *buf, uint32_t *len) {
    uint64_t until;
    if (read_config(device, buf, len) == KERR_OK || read_config(device, buf, len) == KERR_OK) {
        return true;
    }
    for (until = timer_ns() + CONFIG_SECOND_THOUGHT_NS; timer_ns() < until;) {
    }
    return read_config(device, buf, len) == KERR_OK;
}

/* What is on the USB, kept for `/proc/usb`: every device found at boot, a keyboard or not. */
static struct usblist_device on_the_bus[XHCI_DEVICES];
static uint32_t on_the_bus_device[XHCI_DEVICES]; /* which device each line is */
static uint32_t on_the_bus_count;

static void list_device(uint32_t device, uint8_t *buf) {
    struct xhci_device info;
    struct usblist_device *d = &on_the_bus[on_the_bus_count];
    uint32_t len = 0;
    if (on_the_bus_count == XHCI_DEVICES || xhci_device_info(device, &info) != KERR_OK) {
        return;
    }
    *d = (struct usblist_device){.number = device, .root_port = info.port, .route = info.route, .speed = info.speed,
                                 .vendor = info.vendor, .product = info.product, .device_class = info.device_class};
    if (config_read_patiently(device, buf, &len)) {
        usblist_kinds(buf, len, d);
    }
    on_the_bus_device[on_the_bus_count++] = device;
}

/* **A keyboard or mouse plugged in while the system runs** is taken like
 * one found at boot (Matt, 2026-12-29: "I cannot plug in keyboard without
 * restart"): its endpoints, its configuration, the boot protocol, and then
 * its reports to whoever holds /dev/hid. Any other device is only listed. */
void hiddev_usb_came(uint32_t device) {
    uint8_t *buf = kmalloc(CONFIG_ROOM);
    if (buf != NULL) {
        list_device(device, buf);
        if (hid.installed && !hid.restarting) {
            take_device(device, buf);
        }
    }
    kfree(buf);
}

/* The pipes of a device that was pulled out, let go: a keyboard's held keys
 * come up first (an empty report), so no key stays down for ever in what
 * was reading it. */
static void let_go_of(uint32_t device) {
    static const uint8_t nothing_held[8];
    bool was_ours = false;
    for (uint32_t i = 0; i < XHCI_PIPES; i++) {
        struct hid_pipe *p = &hid.pipe[i];
        if (p->protocol == 0 || p->device != device) {
            continue;
        }
        if (p->protocol == USBDESC_KEYBOARD) {
            (void)hidinput_keyboard(p->keyboard, p->device, nothing_held, sizeof nothing_held, &hid.queue);
        }
        p->protocol = 0; /* before its state goes: a report still on its way finds nobody */
        kfree(p->keyboard);
        *p = (struct hid_pipe){0};
        was_ours = true;
    }
    if (was_ours) {
        hid.devices -= hid.devices != 0 ? 1u : 0u;
        kprintf("usbhid: device %u was pulled out\n", device);
        if (hid.holder != NULL) {
            chardev_wake(hid.holder);
        }
    }
}

void hiddev_usb_went(uint32_t device) {
    uint32_t i = 0;
    let_go_of(device);
    while (i < on_the_bus_count && on_the_bus_device[i] != device) {
        i++;
    }
    for (; i + 1u < on_the_bus_count; i++) {
        on_the_bus[i] = on_the_bus[i + 1u];
        on_the_bus_device[i] = on_the_bus_device[i + 1u];
    }
    on_the_bus_count -= i < on_the_bus_count ? 1u : 0u;
}

uint32_t hiddev_usb_text(char *out, uint32_t room) {
    return usblist_text(on_the_bus, on_the_bus_count, out, room);
}

static void take_every_device(void) {
    uint32_t count = xhci_enumerate_all();
    uint8_t *buf = kmalloc(CONFIG_ROOM);
    on_the_bus_count = 0;
    for (uint32_t d = 0; buf != NULL && d < count; d++) {
        list_device(d, buf);
        take_device(d, buf);
    }
    kfree(buf);
}

/* Real-time, above any program's: the pointer and the keys are read however
 * busy the processors are with something else (plan K4.2). Under the
 * interrupt threads (50) and the GPU's scheduler (49). */
#define HID_THREAD_PRIORITY 40u

int hiddev_install(const struct device_owner *owner, bool log_records) {
    int rc;
    take_every_device();
    hid.log = log_records;
    /* **With no keyboard or mouse at boot too**: /dev/hid and the thread are
     * there for the one plugged in later, which until 2026-12-29 found
     * neither and did nothing until a restart. */
    rc = xhci_poll_start();
    rc = rc != KERR_OK && rc != KERR_NOENT ? rc
                       : chardev_register(&(struct chardev){.path = HIDDEV_PATH,
                                                            .ops = &hid_ops,
                                                            .owner = *owner,
                                                            .major = 240u, /* "local/experimental" */
                                                            .minor = HID_MINOR});
    rc = rc != KERR_OK ? rc : sched_start_kernel_thread("usbhid", serve, NULL, HID_THREAD_PRIORITY);
    hid.installed = rc == KERR_OK;
    return rc;
}

int hiddev_restart(void) {
    int rc;
    if (!hid.installed) {
        return KERR_NODEV;
    }
    hid.restarting = true;
    for (uint32_t i = 0; i < XHCI_PIPES; i++) {
        if (hid.pipe[i].keyboard != NULL) {
            kfree(hid.pipe[i].keyboard); /* a keyboard found again gets fresh state: no key is held any more */
        }
        hid.pipe[i] = (struct hid_pipe){0};
    }
    hid.devices = 0;
    take_every_device();
    rc = xhci_poll_start();
    hid.restarting = false;
    return rc == KERR_NOENT ? KERR_OK : rc; /* none there now: one may come */
}
