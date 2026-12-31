#include "kernel/usbraw.h"

#include <stddef.h>

#include "core/bytes.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/usbraw.h"
#include "drivers/xhci.h"
#include "kernel/file.h"
#include "kernel/mem.h"
#include "kernel/usbconfig.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

#define USB_SET_CONFIGURATION 9u

/* An endpoint listened to: the controller's pipe for it. */
struct listened {
    bool up;
    int pipe;
    uint8_t device, endpoint;
};

/* Read and written under the kernel lock: by the usbhid thread (reports),
 * by the watcher (a device going) and by the holder. */
static struct {
    struct file *holder;
    struct listened at[USBRAW_PIPES];
    struct usbraw_queue queue;
    uint64_t controls, reports;
} raw;

static void keep(uint8_t kind, uint8_t device, uint8_t third, const uint8_t *data, uint32_t n) {
    if (raw.holder == NULL) {
        return; /* what comes for nobody is nobody's */
    }
    (void)usbraw_queue_put(&raw.queue, kind, device, third, data, n);
    chardev_wake(raw.holder);
}

void usbraw_report(void *ctx, uint32_t pipe, const uint8_t *data, uint32_t length) {
    (void)ctx;
    for (uint32_t i = 0; i < USBRAW_PIPES; i++) {
        if (raw.at[i].up && raw.at[i].pipe == (int)pipe) {
            raw.reports++;
            keep(USBRAW_REPORT, raw.at[i].device, raw.at[i].endpoint, data, length < USBRAW_DATA_MAX ? length : USBRAW_DATA_MAX);
        }
    }
}

int usbraw_gone(uint32_t device) {
    bool was_ours = false;
    for (uint32_t i = 0; i < USBRAW_PIPES; i++) {
        if (raw.at[i].up && raw.at[i].device == device) {
            raw.at[i] = (struct listened){0};
            was_ours = true;
        }
    }
    if (was_ours) {
        keep(USBRAW_GONE, (uint8_t)device, 0, NULL, 0);
    }
    return was_ours ? KERR_OK : KERR_NOENT;
}

/* Whether a program may hold device `device` (core/usbraw.h says which). */
static bool may_hold(uint32_t device) {
    struct xhci_device info;
    uint8_t *config;
    uint32_t len;
    bool may;
    if (xhci_device_info(device, &info) != KERR_OK) {
        return false;
    }
    if (usbraw_may_hold(info.device_class, NULL, 0)) {
        return true;
    }
    config = kmalloc(USBCONFIG_ROOM);
    len = config != NULL ? usbconfig_read(device, config) : 0u;
    may = usbraw_may_hold(info.device_class, config, len);
    kfree(config);
    return may;
}

/* ── what is written ───────────────────────────────────────────────────── */

/* A control request made, and its answer kept for the next read. */
static int32_t make_a_control_request(const uint8_t *bytes, uint32_t n) {
    static uint8_t data[USBRAW_DATA_MAX];
    struct usbraw_control c;
    struct xhci_setup setup;
    int rc = usbraw_parse_control(bytes, n, &c);
    bool in;
    if (rc != KERR_OK || !may_hold(c.device)) {
        return rc != KERR_OK ? rc : KERR_PERM;
    }
    in = (c.type & 0x80u) != 0u;
    if (c.data != NULL) {
        memcpy(data, c.data, c.length);
    }
    setup = (struct xhci_setup){c.type, c.request, c.value, c.index, c.length};
    rc = xhci_control(c.device, &setup, c.length != 0u ? data : NULL);
    raw.controls++;
    keep(USBRAW_ANSWER, c.device, (uint8_t)(rc < 0 ? -rc : rc), data, rc == KERR_OK && in ? c.length : 0u);
    return (int32_t)n;
}

/* The place of the endpoint in the table, or a free one; -1 with neither. */
static int place_for(const struct usbraw_listen *l) {
    int free_one = -1;
    for (uint32_t i = 0; i < USBRAW_PIPES; i++) {
        if (raw.at[i].up && raw.at[i].device == l->device && raw.at[i].endpoint == l->endpoint) {
            return (int)i;
        }
        free_one = !raw.at[i].up && free_one < 0 ? (int)i : free_one;
    }
    return free_one;
}

/* An endpoint made ready, its device configured, and listened to: the
 * order the xHCI specification gives (kernel/usbbt.c). One listened to
 * already is left as it is. */
static int listen(const struct usbraw_listen *l) {
    struct xhci_setup set = {0x00u, USB_SET_CONFIGURATION, l->configuration, 0, 0};
    int at = place_for(l), pipe, rc;
    if (at < 0 || raw.at[at].up) {
        return at < 0 ? KERR_BUSY : KERR_OK;
    }
    pipe = xhci_interrupt_open(l->device, l->endpoint, l->packet, l->interval);
    if (pipe < 0) {
        return pipe;
    }
    rc = xhci_control(l->device, &set, NULL);
    if (rc != KERR_OK) {
        return rc;
    }
    raw.at[at] = (struct listened){true, pipe, l->device, l->endpoint};
    xhci_interrupt_start(pipe);
    kprintf("usbraw: device %u endpoint %02x is listened to for a program\n", l->device, l->endpoint);
    return KERR_OK;
}

/* The listening request written. */
static int32_t listen_to_an_endpoint(const uint8_t *bytes, uint32_t n) {
    struct usbraw_listen l;
    int rc = usbraw_parse_listen(bytes, n, &l);
    if (rc != KERR_OK || !may_hold(l.device)) {
        return rc != KERR_OK ? rc : KERR_PERM;
    }
    rc = listen(&l);
    return rc == KERR_OK ? (int32_t)n : rc;
}

/* **A device a program may hold is configured and listened to as soon as it
 * is found**: its first configuration, its first interrupt IN endpoint. An
 * EasySMX X20 pad (045e:028e) answers for a few seconds after it is plugged
 * in and then refuses every request, the standard ones included, unless it
 * is configured and its reports are asked for (seen 2026-12-30: configured
 * alone it still fell silent within a minute; listened to it sent 6,109
 * reports). The pad service is started on demand and comes later than
 * that; reports that come for nobody are dropped. One found already
 * silent (it was there while the board started) has its hub port rested
 * and comes again as new. */
void usbraw_came(uint32_t device) {
    struct xhci_device info;
    struct usbraw_listen l;
    uint8_t *config = kmalloc(USBCONFIG_ROOM);
    uint32_t len = config != NULL && xhci_device_info(device, &info) == KERR_OK ? usbconfig_read(device, config) : 0u;
    if (len >= 9u && usbraw_may_hold(info.device_class, config, len) && usbraw_first_interrupt_in(config, len, &l)) {
        l.device = (uint8_t)device;
        (void)listen(&l);
    } else if (len == 0u && config != NULL && usbraw_may_hold(info.device_class, NULL, 0)) {
        (void)xhci_rest(device); /* it will not even say what it is: it has given up, and comes again */
    }
    kfree(config);
}

/* ── /dev/usbraw ───────────────────────────────────────────────────────── */

static int32_t raw_open(struct file *f) {
    if (raw.holder != NULL) {
        return KERR_BUSY;
    }
    raw.holder = f;
    usbraw_queue_begin(&raw.queue);
    return KERR_OK;
}

static void raw_release(struct file *f) {
    if (raw.holder == f) {
        raw.holder = NULL;
    }
}

static int32_t raw_read(struct file *f, void *buf, uint32_t n) {
    static uint8_t packet[USBRAW_PACKET_MAX];
    uint32_t next = usbraw_queue_next(&raw.queue), got;
    (void)f;
    if (next == 0u) {
        return KERR_AGAIN;
    }
    if (n < next) {
        return KERR_INVAL;
    }
    got = usbraw_queue_take(&raw.queue, packet, sizeof packet);
    return uspace_copy_out((virt_t)(uintptr_t)buf, packet, got) == KERR_OK ? (int32_t)got : KERR_FAULT;
}

static int32_t raw_write(struct file *f, const void *buf, uint32_t n) {
    static uint8_t request[USBRAW_WRITE_MAX];
    (void)f;
    if (n == 0u || n > USBRAW_WRITE_MAX) {
        return KERR_INVAL;
    }
    if (uspace_copy_in(request, (virt_t)(uintptr_t)buf, n) != KERR_OK) {
        return KERR_FAULT;
    }
    if (request[0] == USBRAW_CONTROL) {
        return make_a_control_request(request, n);
    }
    return request[0] == USBRAW_LISTEN ? listen_to_an_endpoint(request, n) : KERR_INVAL;
}

static uint32_t raw_poll(struct file *f) {
    (void)f;
    return usbraw_queue_next(&raw.queue) != 0u ? EPOLLIN : 0u;
}

static const struct file_ops raw_ops = {
    .open = raw_open,
    .release = raw_release,
    .read = raw_read,
    .write = raw_write,
    .poll = raw_poll,
};

int usbraw_install(const struct device_owner *owner) {
    const struct chardev node = {.path = USBRAW_PATH, .ops = &raw_ops, .owner = *owner, .major = 240u, .minor = 42u};
    return chardev_register(&node);
}

uint32_t usbraw_text(char *out, uint32_t room) {
    uint32_t at = (uint32_t)kfmt_snprintf(out, room, "held: %s\ncontrols: %llu\nreports: %llu\nwaiting: %u\nlost: %llu\n",
                                          raw.holder != NULL ? "yes" : "no", (unsigned long long)raw.controls,
                                          (unsigned long long)raw.reports, raw.queue.packets, (unsigned long long)raw.queue.lost);
    for (uint32_t i = 0; i < USBRAW_PIPES && at + 48u < room; i++) {
        if (raw.at[i].up) {
            at += (uint32_t)kfmt_snprintf(out + at, room - at, "listened: device %u endpoint %02x\n", raw.at[i].device, raw.at[i].endpoint);
        }
    }
    return at < room ? at : room;
}
