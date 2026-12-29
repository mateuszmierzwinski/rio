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

static struct {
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
    bool no_flush_command; /* it refused SYNCHRONIZE CACHE as unknown: it keeps no cache */
    uint64_t commands, failed, stalls, blocks_read, blocks_written;
    uint8_t sense_key, sense_code, sense_qualifier; /* the last failure's, as the device told it */
} disk;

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
static void clear_halt(uint8_t endpoint) {
    struct xhci_setup clear = {0x02u, USB_CLEAR_FEATURE, 0u, endpoint, 0u};
    disk.stalls++;
    (void)xhci_control(disk.device, &clear, NULL);
}

/* The command's data, XHCI_BULK_MAX at most: a stall there is cleared and the status still read. */
static int move_the_data(const struct usbstor_command *c, uint32_t *moved) {
    int rc = xhci_bulk(c->data_in ? disk.in : disk.out, disk.data_phys, c->data_bytes, moved);
    if (rc == KERR_PIPE) {
        clear_halt(c->data_in ? disk.at.in : disk.at.out);
        return KERR_OK;
    }
    return rc;
}

/* The status wrapper read (once more after a stall, as the transport says) and judged. */
static int take_the_status(void) {
    uint32_t got = 0, residue = 0;
    int rc = xhci_bulk(disk.in, disk.wrapper_phys, USBSTOR_CSW_BYTES, &got);
    if (rc == KERR_PIPE) {
        clear_halt(disk.at.in);
        rc = xhci_bulk(disk.in, disk.wrapper_phys, USBSTOR_CSW_BYTES, &got);
    }
    if (rc != KERR_OK) {
        return rc;
    }
    return usbstor_csw(disk.wrapper, got, disk.tag, &residue) == USBSTOR_PASSED ? KERR_OK : KERR_IO;
}

/* One command: its wrapper out, its data either way, its status in. */
static int command(const struct usbstor_command *c, uint32_t *moved) {
    uint32_t sent = 0;
    int rc;
    *moved = 0;
    disk.tag++;
    disk.commands++;
    usbstor_cbw(disk.wrapper, disk.tag, 0, c);
    rc = xhci_bulk(disk.out, disk.wrapper_phys, USBSTOR_CBW_BYTES, &sent);
    if (rc == KERR_OK && c->data_bytes != 0) {
        rc = move_the_data(c, moved);
    }
    rc = rc == KERR_OK ? take_the_status() : rc;
    disk.failed += rc != KERR_OK ? 1u : 0u;
    return rc;
}

/* Why the last command failed, asked of the device and kept. */
static void ask_why(void) {
    struct usbstor_command sense = usbstor_request_sense();
    uint32_t got = 0;
    if (command(&sense, &got) == KERR_OK) {
        (void)usbstor_sense(disk.data, got, &disk.sense_key, &disk.sense_code, &disk.sense_qualifier);
    }
}

static void wait_ms(uint32_t ms) {
    for (uint64_t until = timer_ns() + (uint64_t)ms * 1000000u; timer_ns() < until;) {
    }
}

/* TEST UNIT READY until it passes: a failure is asked about (which also clears a unit attention). */
static int wait_until_ready(void) {
    struct usbstor_command ready = usbstor_test_unit_ready();
    uint32_t none = 0;
    for (uint32_t i = 0; i < READY_TRIES; i++) {
        if (command(&ready, &none) == KERR_OK) {
            return KERR_OK;
        }
        ask_why();
        wait_ms(100);
    }
    return KERR_TIMEDOUT;
}

static int ask_how_big(void) {
    struct usbstor_command ten = usbstor_read_capacity10(), sixteen = usbstor_read_capacity16();
    uint32_t got = 0;
    bool needs16 = false;
    int rc = command(&ten, &got);
    if (rc == KERR_OK && got >= 8u && usbstor_capacity10(disk.data, &disk.blocks, &disk.block_bytes, &needs16)) {
        return KERR_OK;
    }
    if (rc != KERR_OK || !needs16) {
        return rc != KERR_OK ? rc : KERR_IO;
    }
    rc = command(&sixteen, &got);
    return rc == KERR_OK && got >= 12u && usbstor_capacity16(disk.data, &disk.blocks, &disk.block_bytes) ? KERR_OK : KERR_IO;
}

static void ask_who(void) {
    struct usbstor_command inquiry = usbstor_inquiry();
    uint32_t got = 0;
    if (command(&inquiry, &got) != KERR_OK ||
        !usbstor_identity(disk.data, got, disk.maker, disk.product, &disk.removable)) {
        disk.maker[0] = disk.product[0] = '\0';
    }
}

/* Whether device `d` has a storage interface this driver speaks; its endpoints in `disk.at`. */
static bool is_storage(uint32_t d, uint8_t *buf) {
    struct xhci_setup get = {0x80u, 6u, 0x0200u, 0, 9u};
    uint32_t total;
    if (xhci_control(d, &get, buf) != KERR_OK) {
        return false;
    }
    total = (uint32_t)buf[2] | ((uint32_t)buf[3] << 8);
    get.length = (uint16_t)(total < 9u ? 9u : total > CONFIG_ROOM ? CONFIG_ROOM : total);
    return xhci_control(d, &get, buf) == KERR_OK && usbdesc_storage(buf, get.length, &disk.at) == KERR_OK;
}

/* The endpoints made ready, then the configuration: the order the xHCI specification gives. */
static int open_the_device(void) {
    struct xhci_setup set = {0x00u, USB_SET_CONFIGURATION, disk.at.value, 0, 0};
    disk.in = xhci_bulk_open(disk.device, disk.at.in, disk.at.packet_in, disk.at.burst_in);
    disk.out = xhci_bulk_open(disk.device, disk.at.out, disk.at.packet_out, disk.at.burst_out);
    if (disk.in < 0 || disk.out < 0) {
        return disk.in < 0 ? disk.in : disk.out;
    }
    if (disk.wrapper == NULL) { /* kept from one disk to the next */
        disk.wrapper = xhci_dma_page(&disk.wrapper_phys);
        disk.data = xhci_dma_run(&disk.data_phys);
    }
    if (disk.wrapper == NULL || disk.data == NULL) {
        return KERR_NOMEM;
    }
    return xhci_control(disk.device, &set, NULL);
}

static int bring_up(void) {
    bool mine = take_the_turn();
    int rc = open_the_device();
    if (rc == KERR_OK) {
        disk.no_flush_command = false;
        ask_who();
        rc = wait_until_ready();
        rc = rc == KERR_OK ? ask_how_big() : rc;
    }
    disk.up = rc == KERR_OK;
    give_the_turn(mine);
    return rc;
}

int usbdisk_install(void) {
    uint32_t count = xhci_enumerate_all();
    uint8_t *buf = kmalloc(CONFIG_ROOM);
    int rc = KERR_NOENT;
    for (uint32_t d = 0; buf != NULL && d < count && rc == KERR_NOENT; d++) {
        if (is_storage(d, buf)) {
            disk.device = d;
            rc = bring_up();
        }
    }
    kfree(buf);
    if (rc == KERR_OK) {
        kprintf("usbdisk: %s %s, %llu blocks of %u bytes (%llu MiB)%s\n", disk.maker, disk.product,
                (unsigned long long)disk.blocks, disk.block_bytes,
                (unsigned long long)(disk.blocks * disk.block_bytes >> 20), disk.removable ? ", removable" : "");
    }
    return rc;
}

bool usbdisk_restart(void) {
    uint64_t blocks = disk.blocks;
    if (!disk.up) {
        return true;
    }
    disk.up = false;
    if (usbdisk_install() == KERR_OK && disk.blocks != blocks) {
        disk.up = false; /* another disk: the volumes of the one before must not read it */
    }
    return disk.up;
}

int usbdisk_attach(uint32_t device) {
    uint8_t *buf = disk.up ? NULL : kmalloc(CONFIG_ROOM);
    int rc = KERR_NOENT;
    if (buf != NULL && is_storage(device, buf)) {
        disk.device = device;
        rc = bring_up();
    }
    kfree(buf);
    if (rc == KERR_OK) {
        kprintf("usbdisk: %s %s came, %llu MiB\n", disk.maker, disk.product,
                (unsigned long long)(disk.blocks * disk.block_bytes >> 20));
    }
    return disk.up && rc != KERR_OK ? KERR_BUSY : rc;
}

bool usbdisk_gone(uint32_t device) {
    if (!disk.up || disk.device != device) {
        return false;
    }
    disk.up = false;
    kprintf("usbdisk: %s %s was pulled out\n", disk.maker, disk.product);
    return true;
}

bool usbdisk_present(void) {
    return disk.up;
}

uint64_t usbdisk_blocks(void) {
    return disk.up ? disk.blocks : 0;
}

uint32_t usbdisk_block_bytes(void) {
    return disk.up ? disk.block_bytes : 0;
}

static int range_ok(uint64_t lba, uint32_t count) {
    if (!disk.up) {
        return KERR_NODEV;
    }
    return count == 0 || lba > disk.blocks || count > disk.blocks - lba ? KERR_INVAL : KERR_OK;
}

int usbdisk_read(uint64_t lba, uint32_t count, void *buf) {
    uint32_t per = XHCI_BULK_MAX / disk.block_bytes;
    int rc = range_ok(lba, count);
    for (uint32_t done = 0; rc == KERR_OK && done < count;) {
        uint32_t n = count - done < per ? count - done : per, got = 0;
        struct usbstor_command c = usbstor_read(lba + done, n, disk.block_bytes);
        bool mine = take_the_turn();
        rc = command(&c, &got);
        rc = rc == KERR_OK && got != n * disk.block_bytes ? KERR_IO : rc;
        for (uint32_t i = 0; rc == KERR_OK && i < got; i++) {
            ((uint8_t *)buf)[(uint64_t)done * disk.block_bytes + i] = disk.data[i];
        }
        give_the_turn(mine);
        done += n;
        disk.blocks_read += rc == KERR_OK ? n : 0u;
    }
    return rc;
}

int usbdisk_write(uint64_t lba, uint32_t count, const void *buf) {
    uint32_t per = XHCI_BULK_MAX / disk.block_bytes;
    int rc = range_ok(lba, count);
    for (uint32_t done = 0; rc == KERR_OK && done < count;) {
        uint32_t n = count - done < per ? count - done : per, sent = 0;
        struct usbstor_command c = usbstor_write(lba + done, n, disk.block_bytes);
        bool mine = take_the_turn();
        for (uint32_t i = 0; i < n * disk.block_bytes; i++) {
            disk.data[i] = ((const uint8_t *)buf)[(uint64_t)done * disk.block_bytes + i];
        }
        rc = command(&c, &sent);
        give_the_turn(mine);
        done += n;
        disk.blocks_written += rc == KERR_OK ? n : 0u;
    }
    return rc;
}

/* SYNCHRONIZE CACHE. A device that says it knows no such command (ILLEGAL
 * REQUEST: many flash sticks, which keep no write cache) has nothing to
 * flush, so that answer is success, and the command is not sent to it again. */
int usbdisk_flush(void) {
    struct usbstor_command c = usbstor_synchronize_cache();
    uint32_t none = 0;
    bool mine;
    int rc;
    if (!disk.up) {
        return KERR_NODEV;
    }
    if (disk.no_flush_command) {
        return KERR_OK;
    }
    mine = take_the_turn();
    rc = command(&c, &none);
    if (rc == KERR_IO) {
        ask_why();
        disk.no_flush_command = disk.sense_key == SENSE_ILLEGAL_REQUEST;
    }
    give_the_turn(mine);
    return disk.no_flush_command ? KERR_OK : rc;
}

const char *usbdisk_model(void) {
    static char model[48];
    if (!disk.up) {
        return "";
    }
    (void)kfmt_snprintf(model, sizeof model, "%s %s", disk.maker, disk.product);
    return model;
}

uint32_t usbdisk_text(char *out, uint32_t room) {
    if (!disk.up) {
        return (uint32_t)kfmt_snprintf(out, room, "present: no\n");
    }
    return (uint32_t)kfmt_snprintf(out, room,
                                   "present: yes\nmaker: %s\nproduct: %s\nremovable: %s\nblocks: %llu\nblock_bytes: %u\n"
                                   "commands: %llu\nfailed: %llu\nstalls: %llu\nblocks_read: %llu\nblocks_written: %llu\n"
                                   "last_sense: %x/%02x/%02x\nwaited_for_a_turn: %llu\n",
                                   disk.maker, disk.product, disk.removable ? "yes" : "no",
                                   (unsigned long long)disk.blocks, disk.block_bytes, (unsigned long long)disk.commands,
                                   (unsigned long long)disk.failed, (unsigned long long)disk.stalls,
                                   (unsigned long long)disk.blocks_read, (unsigned long long)disk.blocks_written,
                                   disk.sense_key, disk.sense_code, disk.sense_qualifier,
                                   (unsigned long long)turn.waited);
}
