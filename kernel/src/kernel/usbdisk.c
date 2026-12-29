#include "kernel/usbdisk.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/console.h"
#include "core/errno.h"
#include "core/usbdesc.h"
#include "core/usbstor.h"
#include "drivers/xhci.h"
#include "kernel/irqwait.h"
#include "kernel/mem.h"
#include "lib/kfmt.h"

#define CONFIG_ROOM 512u
#define READY_TRIES 20u /* a drive just powered answers "not ready yet" for a while */
#define SENSE_ILLEGAL_REQUEST 5u /* the key of "no such command" */
#define USB_SET_CONFIGURATION 9u
#define USB_CLEAR_FEATURE 1u

struct usb_disk {
    bool up;
    uint32_t device;
    struct usbdesc_storage at;
    int in, out;       /* the bulk pipes */
    uint8_t *wrapper;  /* the command's wrapper going out, its status coming back */
    phys_t wrapper_phys;
    uint8_t *data;     /* a page of the command's data */
    phys_t data_phys;
    uint32_t tag;
    uint64_t blocks;
    uint32_t block_bytes;
    char maker[9], product[17];
    bool removable;
    bool kept; /* down, and its number not to be given out: volumes of the disk that had it are still open */
    bool no_flush_command; /* it refused SYNCHRONIZE CACHE as unknown: it keeps no cache */
    uint64_t commands, failed, stalls, blocks_read, blocks_written;
    uint8_t sense_key, sense_code, sense_qualifier; /* the last failure's, as the device told it */
};

/* Every USB disk there is room for: a disk keeps its number (0: `sda`) from
 * when it comes until it goes, and the number is free for the next then. */
static struct usb_disk disks[USBDISK_MAX];

static struct usb_disk *disk_number(uint32_t n) {
    return n < USBDISK_MAX && disks[n].up ? &disks[n] : NULL;
}

/* **One command at a time.** A command is three transfers (its wrapper, its
 * data, its status) over buffers the driver keeps, and once the controller's
 * waits let the kernel lock go two threads can be here together: two volumes
 * of one stick written at once had their commands' steps interleaved, and the
 * stick stopped answering (2026-12-29, on the board). A caller holds the turn
 * from before it fills the data page until after it has read it. */
static struct irqwait_device turn;

static bool take_the_turn(void) {
    bool taken = xhci_waits_are_unlocked();
    if (taken) {
        irqwait_device_take(&turn);
    }
    return taken;
}

static void give_the_turn(bool taken) {
    if (taken) {
        irqwait_device_give(&turn);
    }
}

/* The device's own halt of an endpoint cleared (the controller's side is `xhci_bulk`'s). */
static void clear_halt(struct usb_disk *d, uint8_t endpoint) {
    struct xhci_setup clear = {0x02u, USB_CLEAR_FEATURE, 0u, endpoint, 0u};
    d->stalls++;
    (void)xhci_control(d->device, &clear, NULL);
}

/* The command's data, XHCI_BULK_MAX at most: a stall there is cleared and the status still read. */
static int move_the_data(struct usb_disk *d, const struct usbstor_command *c, uint32_t *moved) {
    int rc = xhci_bulk(c->data_in ? d->in : d->out, d->data_phys, c->data_bytes, moved);
    if (rc == KERR_PIPE) {
        clear_halt(d, c->data_in ? d->at.in : d->at.out);
        return KERR_OK;
    }
    return rc;
}

/* The status wrapper read (once more after a stall, as the transport says) and judged. */
static int take_the_status(struct usb_disk *d) {
    uint32_t got = 0, residue = 0;
    int rc = xhci_bulk(d->in, d->wrapper_phys, USBSTOR_CSW_BYTES, &got);
    if (rc == KERR_PIPE) {
        clear_halt(d, d->at.in);
        rc = xhci_bulk(d->in, d->wrapper_phys, USBSTOR_CSW_BYTES, &got);
    }
    if (rc != KERR_OK) {
        return rc;
    }
    return usbstor_csw(d->wrapper, got, d->tag, &residue) == USBSTOR_PASSED ? KERR_OK : KERR_IO;
}

/* One command: its wrapper out, its data either way, its status in. */
static int command(struct usb_disk *d, const struct usbstor_command *c, uint32_t *moved) {
    uint32_t sent = 0;
    int rc;
    *moved = 0;
    d->tag++;
    d->commands++;
    usbstor_cbw(d->wrapper, d->tag, 0, c);
    rc = xhci_bulk(d->out, d->wrapper_phys, USBSTOR_CBW_BYTES, &sent);
    if (rc == KERR_OK && c->data_bytes != 0) {
        rc = move_the_data(d, c, moved);
    }
    rc = rc == KERR_OK ? take_the_status(d) : rc;
    d->failed += rc != KERR_OK ? 1u : 0u;
    return rc;
}

/* Why the last command failed, asked of the device and kept. */
static void ask_why(struct usb_disk *d) {
    struct usbstor_command sense = usbstor_request_sense();
    uint32_t got = 0;
    if (command(d, &sense, &got) == KERR_OK) {
        (void)usbstor_sense(d->data, got, &d->sense_key, &d->sense_code, &d->sense_qualifier);
    }
}

static void wait_ms(uint32_t ms) {
    for (uint64_t until = timer_ns() + (uint64_t)ms * 1000000u; timer_ns() < until;) {
    }
}

/* TEST UNIT READY until it passes: a failure is asked about (which also clears a unit attention). */
static int wait_until_ready(struct usb_disk *d) {
    struct usbstor_command ready = usbstor_test_unit_ready();
    uint32_t none = 0;
    for (uint32_t i = 0; i < READY_TRIES; i++) {
        if (command(d, &ready, &none) == KERR_OK) {
            return KERR_OK;
        }
        ask_why(d);
        wait_ms(100);
    }
    return KERR_TIMEDOUT;
}

static int ask_how_big(struct usb_disk *d) {
    struct usbstor_command ten = usbstor_read_capacity10(), sixteen = usbstor_read_capacity16();
    uint32_t got = 0;
    bool needs16 = false;
    int rc = command(d, &ten, &got);
    if (rc == KERR_OK && got >= 8u && usbstor_capacity10(d->data, &d->blocks, &d->block_bytes, &needs16)) {
        return KERR_OK;
    }
    if (rc != KERR_OK || !needs16) {
        return rc != KERR_OK ? rc : KERR_IO;
    }
    rc = command(d, &sixteen, &got);
    return rc == KERR_OK && got >= 12u && usbstor_capacity16(d->data, &d->blocks, &d->block_bytes) ? KERR_OK : KERR_IO;
}

static void ask_who(struct usb_disk *d) {
    struct usbstor_command inquiry = usbstor_inquiry();
    uint32_t got = 0;
    if (command(d, &inquiry, &got) != KERR_OK ||
        !usbstor_identity(d->data, got, d->maker, d->product, &d->removable)) {
        d->maker[0] = d->product[0] = '\0';
    }
}

/* Whether device `device` has a storage interface this driver speaks; its endpoints in `at`. */
static bool is_storage(uint32_t device, uint8_t *buf, struct usbdesc_storage *at) {
    struct xhci_setup get = {0x80u, 6u, 0x0200u, 0, 9u};
    uint32_t total;
    if (xhci_control(device, &get, buf) != KERR_OK) {
        return false;
    }
    total = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8);
    get.length = (uint16_t)(total < 9u ? 9u : total > CONFIG_ROOM ? CONFIG_ROOM : total);
    return xhci_control(device, &get, buf) == KERR_OK && usbdesc_storage(buf, get.length, at) == KERR_OK;
}

/* The endpoints made ready, then the configuration: the order the xHCI specification gives. */
static int open_the_device(struct usb_disk *d) {
    struct xhci_setup set = {0x00u, USB_SET_CONFIGURATION, d->at.value, 0, 0};
    d->in = xhci_bulk_open(d->device, d->at.in, d->at.packet_in, d->at.burst_in);
    d->out = xhci_bulk_open(d->device, d->at.out, d->at.packet_out, d->at.burst_out);
    if (d->in < 0 || d->out < 0) {
        return d->in < 0 ? d->in : d->out;
    }
    if (d->wrapper == NULL) { /* kept from one disk to the next */
        d->wrapper = xhci_dma_page(&d->wrapper_phys);
        d->data = xhci_dma_run(&d->data_phys);
    }
    if (d->wrapper == NULL || d->data == NULL) {
        return KERR_NOMEM;
    }
    return xhci_control(d->device, &set, NULL);
}

static int bring_up(struct usb_disk *d) {
    bool mine = take_the_turn();
    int rc = open_the_device(d);
    if (rc == KERR_OK) {
        d->no_flush_command = false;
        ask_who(d);
        rc = wait_until_ready(d);
        rc = rc == KERR_OK ? ask_how_big(d) : rc;
    }
    d->up = rc == KERR_OK;
    give_the_turn(mine);
    return rc;
}

/* The first number no disk has and nobody keeps, or NULL. */
static struct usb_disk *spare_disk(void) {
    for (uint32_t n = 0; n < USBDISK_MAX; n++) {
        if (!disks[n].up && !disks[n].kept) {
            return &disks[n];
        }
    }
    return NULL;
}

static bool is_taken(uint32_t device) {
    for (uint32_t n = 0; n < USBDISK_MAX; n++) {
        if (disks[n].up && disks[n].device == device) {
            return true;
        }
    }
    return false;
}

void usbdisk_keep_number(uint32_t n, bool kept) {
    if (n < USBDISK_MAX) {
        disks[n].kept = kept;
    }
}

int usbdisk_attach(uint32_t device) {
    struct usb_disk *d = spare_disk();
    uint8_t *buf = is_taken(device) ? NULL : kmalloc(CONFIG_ROOM);
    struct usbdesc_storage at;
    int rc = KERR_NOENT;
    if (buf != NULL && is_storage(device, buf, &at)) {
        rc = KERR_BUSY;
        if (d != NULL) {
            d->device = device;
            d->at = at;
            rc = bring_up(d);
        }
    }
    kfree(buf);
    if (rc != KERR_OK) {
        return rc;
    }
    kprintf("usbdisk: %s %s, %llu blocks of %u bytes (%llu MiB)%s, as disk %u\n", d->maker, d->product,
            (unsigned long long)d->blocks, d->block_bytes, (unsigned long long)(d->blocks * d->block_bytes >> 20),
            d->removable ? ", removable" : "", (uint32_t)(d - disks));
    return (int)(d - disks);
}

int usbdisk_install(void) {
    uint32_t count = xhci_enumerate_all();
    int up = 0;
    for (uint32_t device = 0; device < count; device++) {
        int rc = usbdisk_attach(device);
        up += rc >= 0 ? 1 : 0;
        if (rc < 0 && rc != KERR_NOENT && rc != KERR_BUSY) {
            kprintf("usbdisk: the storage device %u would not come up (rc %d)\n", device, rc);
        }
    }
    return up;
}

uint32_t usbdisk_restart(void) {
    uint32_t lost = 0;
    for (uint32_t n = 0; n < USBDISK_MAX; n++) {
        struct usb_disk *d = &disks[n];
        uint64_t blocks = d->blocks;
        if (!d->up) {
            continue;
        }
        if (bring_up(d) != KERR_OK || d->blocks != blocks) {
            d->up = false; /* gone, or another disk: the volumes of the one before must not read it */
            lost |= 1u << n;
        }
    }
    return lost;
}

int usbdisk_gone(uint32_t device) {
    for (uint32_t n = 0; n < USBDISK_MAX; n++) {
        if (disks[n].up && disks[n].device == device) {
            disks[n].up = false;
            kprintf("usbdisk: %s %s was pulled out\n", disks[n].maker, disks[n].product);
            return (int)n;
        }
    }
    return KERR_NOENT;
}

bool usbdisk_present(uint32_t n) {
    return disk_number(n) != NULL;
}

uint64_t usbdisk_blocks(uint32_t n) {
    const struct usb_disk *d = disk_number(n);
    return d != NULL ? d->blocks : 0;
}

uint32_t usbdisk_block_bytes(uint32_t n) {
    const struct usb_disk *d = disk_number(n);
    return d != NULL ? d->block_bytes : 0;
}

static int range_ok(const struct usb_disk *d, uint64_t lba, uint32_t count) {
    if (d == NULL) {
        return KERR_NODEV;
    }
    return count == 0 || lba > d->blocks || count > d->blocks - lba ? KERR_INVAL : KERR_OK;
}

int usbdisk_read(uint32_t number, uint64_t lba, uint32_t count, void *buf) {
    struct usb_disk *d = disk_number(number);
    int rc = range_ok(d, lba, count);
    uint32_t per = rc == KERR_OK ? XHCI_BULK_MAX / d->block_bytes : 1u;
    for (uint32_t done = 0; rc == KERR_OK && done < count;) {
        uint32_t n = count - done < per ? count - done : per, got = 0;
        struct usbstor_command c = usbstor_read(lba + done, n, d->block_bytes);
        bool mine = take_the_turn();
        rc = command(d, &c, &got);
        rc = rc == KERR_OK && got != n * d->block_bytes ? KERR_IO : rc;
        for (uint32_t i = 0; rc == KERR_OK && i < got; i++) {
            ((uint8_t *)buf)[(uint64_t)done * d->block_bytes + i] = d->data[i];
        }
        give_the_turn(mine);
        done += n;
        d->blocks_read += rc == KERR_OK ? n : 0u;
    }
    return rc;
}

int usbdisk_write(uint32_t number, uint64_t lba, uint32_t count, const void *buf) {
    struct usb_disk *d = disk_number(number);
    int rc = range_ok(d, lba, count);
    uint32_t per = rc == KERR_OK ? XHCI_BULK_MAX / d->block_bytes : 1u;
    for (uint32_t done = 0; rc == KERR_OK && done < count;) {
        uint32_t n = count - done < per ? count - done : per, sent = 0;
        struct usbstor_command c = usbstor_write(lba + done, n, d->block_bytes);
        bool mine = take_the_turn();
        for (uint32_t i = 0; i < n * d->block_bytes; i++) {
            d->data[i] = ((const uint8_t *)buf)[(uint64_t)done * d->block_bytes + i];
        }
        rc = command(d, &c, &sent);
        give_the_turn(mine);
        done += n;
        d->blocks_written += rc == KERR_OK ? n : 0u;
    }
    return rc;
}

/* SYNCHRONIZE CACHE. A device that says it knows no such command (ILLEGAL
 * REQUEST: many flash sticks, which keep no write cache) has nothing to
 * flush, so that answer is success, and the command is not sent to it again. */
int usbdisk_flush(uint32_t number) {
    struct usb_disk *d = disk_number(number);
    struct usbstor_command c = usbstor_synchronize_cache();
    uint32_t none = 0;
    bool mine;
    int rc;
    if (d == NULL || d->no_flush_command) {
        return d == NULL ? KERR_NODEV : KERR_OK;
    }
    mine = take_the_turn();
    rc = command(d, &c, &none);
    if (rc == KERR_IO) {
        ask_why(d);
        d->no_flush_command = d->sense_key == SENSE_ILLEGAL_REQUEST;
    }
    give_the_turn(mine);
    return d->no_flush_command ? KERR_OK : rc;
}

const char *usbdisk_model(uint32_t n) {
    static char model[USBDISK_MAX][48];
    const struct usb_disk *d = n < USBDISK_MAX ? &disks[n] : NULL;
    if (d == NULL || d->maker[0] == '\0') {
        return "";
    }
    (void)kfmt_snprintf(model[n], sizeof model[n], "%s %s", d->maker, d->product);
    return model[n];
}

/* One disk's lines of /proc/usbdisk. */
static uint32_t disk_text(const struct usb_disk *d, char *out, uint32_t room) {
    return (uint32_t)kfmt_snprintf(out, room,
                                   "disk: %u\nmaker: %s\nproduct: %s\nremovable: %s\nblocks: %llu\nblock_bytes: %u\n"
                                   "commands: %llu\nfailed: %llu\nstalls: %llu\nblocks_read: %llu\nblocks_written: %llu\n"
                                   "last_sense: %x/%02x/%02x\n",
                                   (uint32_t)(d - disks), d->maker, d->product, d->removable ? "yes" : "no",
                                   (unsigned long long)d->blocks, d->block_bytes, (unsigned long long)d->commands,
                                   (unsigned long long)d->failed, (unsigned long long)d->stalls,
                                   (unsigned long long)d->blocks_read, (unsigned long long)d->blocks_written,
                                   d->sense_key, d->sense_code, d->sense_qualifier);
}

uint32_t usbdisk_text(char *out, uint32_t room) {
    uint32_t at = 0, up = 0;
    for (uint32_t n = 0; n < USBDISK_MAX; n++) {
        up += disks[n].up ? 1u : 0u;
    }
    at = (uint32_t)kfmt_snprintf(out, room, "present: %s\ndisks: %u\nwaited_for_a_turn: %llu\n", up != 0 ? "yes" : "no", up,
                                 (unsigned long long)turn.waited);
    for (uint32_t n = 0; n < USBDISK_MAX && at < room; n++) {
        if (disks[n].up) {
            at += disk_text(&disks[n], out + at, room - at);
        }
    }
    return at < room ? at : room;
}
