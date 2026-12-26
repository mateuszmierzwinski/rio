#include "kernel/vpudev.h"

#include <stdbool.h>
#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/bytes.h"
#include "core/console.h"
#include "core/errno.h"
#include "drivers/vpu_jh7110.h"
#include "kernel/dmamem.h"
#include "kernel/mem.h"
#include "kernel/procfs.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "kernel/xfsmount.h"
#include "lib/kfmt.h"

#define FIRMWARE_PATH "/lib/firmware/wave511/wave511_dec_fw.bin"
#define MIB (1024u * 1024u)
#define CODE_BYTES (2u * MIB) /* the firmware's room: at least twice its file */
#define TEMP_BYTES (1u * MIB) /* its scratch, straight after */
#define REMAP_PAGE_BYTES MIB  /* the unit's own processor sees the code through pages of this size */
#define BUSY_LIMIT_NS 10000000000ull /* what Linux allows a command */
#define FIO_LIMIT_NS 100000000ull

/* The unit's registers (byte offsets), by what they are for. */
enum {
    R_POWER_CONF = 0x0000,
    R_FIO_CTRL = 0x0020, /* the indirect registers: address and go */
    R_FIO_DATA = 0x0024,
    R_HOST_INT_REQ = 0x0038,
    R_REMAP_CTRL = 0x0060,
    R_REMAP_VADDR = 0x0064,
    R_REMAP_PADDR = 0x0068,
    R_REMAP_CORE_START = 0x006c,
    R_BUSY = 0x0070,
    R_CONFIG0 = 0x0098,
    R_COMMAND = 0x0100, /* 0x100..0x1ff: the command and its arguments */
    R_QUERY_OPTION = 0x0104,
    R_RET_SUCCESS = 0x0108,
    R_RET_FAIL_REASON = 0x010c,
    R_CODE_BASE = 0x0110,
    R_CODE_SIZE = 0x0114,
    R_CODE_PARAM = 0x0118,
    R_TEMP_BASE = 0x011c,
    R_TEMP_SIZE = 0x0120,
    R_HW_OPTION = 0x012c,
    R_SEC_AXI_PARAM = 0x0180,
    R_COMMAND_END = 0x0200,
    /* answers to the "who are you" query */
    R_RET_FW_VERSION = 0x0118,
    R_RET_PRODUCT_NAME = 0x011c,
    R_RET_PRODUCT_VERSION = 0x0120,
    R_RET_STD_DEF0 = 0x0124,
    R_RET_STD_DEF1 = 0x0128,
    R_RET_FEATURES = 0x012c,
    R_RET_CUSTOMER = 0x0140,
    /* indirect */
    F_BACKBONE_AXI_ID = 0xfe0c,
    F_BACKBONE_EXT_ADDR = 0xfec0,
    F_BACKBONE_AXI_PARAM = 0xfee0,
};

#define FIO_WRITE (1u << 16)
#define FIO_READY (1u << 31)
#define CONFIG0_BACKBONE (1u << 16)
#define COMMAND_INIT 0x0001u
#define COMMAND_QUERY 0x4000u
#define QUERY_WHO 0u

static struct dma_mem common; /* the firmware's code and scratch: one run, past the caches */
static struct vpu_firmware fw = {.rc = KERR_NODEV};

static uint32_t rd(uint32_t offset) {
    return vpu_jh7110_read(offset);
}

static void wr(uint32_t offset, uint32_t value) {
    vpu_jh7110_write(offset, value);
}

/* Sleeps a millisecond at a time until the register reads `want` under
 * `mask`: a command takes the firmware milliseconds, and the kernel lock is
 * not held for them. */
static int wait_for(uint32_t offset, uint32_t mask, uint32_t want, uint64_t limit_ns) {
    uint64_t until = timer_ns() + limit_ns;
    while ((rd(offset) & mask) != want) {
        if (timer_ns() > until) {
            return KERR_TIMEDOUT;
        }
        (void)sched_sleep_until(timer_ns() + 1000000ull);
    }
    return KERR_OK;
}

static void write_indirect(uint32_t address, uint32_t value) {
    wr(R_FIO_DATA, value);
    wr(R_FIO_CTRL, (address & 0xffffu) | FIO_WRITE);
    if (wait_for(R_FIO_CTRL, FIO_READY, FIO_READY, FIO_LIMIT_NS) != KERR_OK) {
        kprintf("vpu: indirect register 0x%x did not take its value\n", address);
    }
}

/* One megabyte of the code at `index` megabytes of the unit's processor's
 * own address space. */
static void remap_code_page(uint32_t code, uint32_t index) {
    wr(R_REMAP_CTRL, (1u << 31) | (index << 12) | (1u << 11) | ((REMAP_PAGE_BYTES >> 12) & 0x1ffu));
    wr(R_REMAP_VADDR, index * REMAP_PAGE_BYTES);
    wr(R_REMAP_PADDR, code + index * REMAP_PAGE_BYTES);
}

/* Where the code and scratch lie, and everything the firmware's start reads. */
static void describe_the_memory(uint32_t code) {
    wr(R_POWER_CONF, 0);
    for (uint32_t r = R_COMMAND; r < R_COMMAND_END; r += 4u) {
        wr(r, 0);
    }
    remap_code_page(code, 0);
    remap_code_page(code, 1);
    wr(R_CODE_BASE, code);
    wr(R_CODE_SIZE, CODE_BYTES);
    wr(R_CODE_PARAM, 0);
    wr(R_TEMP_BASE, code + CODE_BYTES);
    wr(R_TEMP_SIZE, TEMP_BYTES);
    wr(R_HW_OPTION, 0);
    write_indirect(F_BACKBONE_EXT_ADDR, 0);
    write_indirect(F_BACKBONE_AXI_PARAM, 0);
    wr(R_SEC_AXI_PARAM, 0);
    if ((rd(R_CONFIG0) & CONFIG0_BACKBONE) != 0) {
        write_indirect(F_BACKBONE_AXI_ID, 0);
    }
}

/* KERR_OK when the unit took the last command; its reason kept when not. */
static int the_command_was_taken(void) {
    if (rd(R_RET_SUCCESS) != 0) {
        return KERR_OK;
    }
    fw.fail = rd(R_RET_FAIL_REASON);
    kprintf("vpu: the unit refused a command, reason 0x%x\n", fw.fail);
    return KERR_IO;
}

static int start_the_firmware(void) {
    uint64_t from = timer_ns();
    int rc;
    wr(R_BUSY, 1);
    wr(R_COMMAND, COMMAND_INIT);
    wr(R_REMAP_CORE_START, 1);
    rc = wait_for(R_BUSY, UINT32_MAX, 0, BUSY_LIMIT_NS);
    fw.took_ms = (uint32_t)((timer_ns() - from) / 1000000ull);
    if (rc != KERR_OK) {
        kprintf("vpu: the firmware did not start (still busy after %u ms)\n", fw.took_ms);
        return rc;
    }
    return the_command_was_taken();
}

static int ask_who_it_is(void) {
    int rc;
    wr(R_QUERY_OPTION, QUERY_WHO);
    wr(R_BUSY, 1);
    wr(R_COMMAND, COMMAND_QUERY);
    wr(R_HOST_INT_REQ, 1);
    rc = wait_for(R_BUSY, UINT32_MAX, 0, BUSY_LIMIT_NS);
    rc = rc != KERR_OK ? rc : the_command_was_taken();
    if (rc != KERR_OK) {
        return rc;
    }
    fw.version = rd(R_RET_FW_VERSION);
    fw.product_name = rd(R_RET_PRODUCT_NAME);
    fw.product_version = rd(R_RET_PRODUCT_VERSION);
    fw.std_def0 = rd(R_RET_STD_DEF0), fw.std_def1 = rd(R_RET_STD_DEF1);
    fw.features = rd(R_RET_FEATURES);
    fw.customer = rd(R_RET_CUSTOMER);
    return KERR_OK;
}

/* The firmware file into the unit's memory: one run, below 4 GiB (the unit's
 * address registers are 32 bits wide), past the caches (it does not look in
 * them). */
static int load_the_firmware(uint32_t *code) {
    static const struct dma_request want = {.name = "vpu-firmware", .bytes = CODE_BYTES + TEMP_BYTES, .one_run = true};
    uint8_t *file = NULL;
    uint32_t size = 0;
    int rc = xfsmount_read_file(FIRMWARE_PATH, CODE_BYTES / 2u, &file, &size);
    if (rc != KERR_OK) {
        kprintf("vpu: %s could not be read (rc %d)\n", FIRMWARE_PATH, rc);
        return rc;
    }
    rc = common.area != NULL ? KERR_OK : dma_alloc(&want, &common);
    if (rc == KERR_OK && dma_address(&common, common.bytes - 1u) > UINT32_MAX) {
        kprintf("vpu: its memory lies above 4 GiB, where the unit cannot reach\n");
        rc = KERR_NOMEM;
    }
    if (rc == KERR_OK) {
        memcpy(common.cpu, file, size);
        dma_publish();
        *code = (uint32_t)dma_address(&common, 0);
    }
    kfree(file);
    return rc;
}

int vpudev_boot(void) {
    uint32_t code = 0;
    if (fw.rc == KERR_OK) {
        return KERR_OK;
    }
    fw.rc = vpu_jh7110_on();
    fw.rc = fw.rc != KERR_OK ? fw.rc : load_the_firmware(&code);
    if (fw.rc != KERR_OK) {
        return fw.rc;
    }
    describe_the_memory(code);
    fw.rc = start_the_firmware();
    fw.rc = fw.rc != KERR_OK ? fw.rc : ask_who_it_is();
    kprintf("vpu: firmware %s (rc %d), revision %u, started in %u ms\n", fw.rc == KERR_OK ? "running" : "NOT running",
            fw.rc, fw.version, fw.took_ms);
    return fw.rc;
}

void vpudev_firmware(struct vpu_firmware *out) {
    *out = fw;
}

static uint32_t status(char *out, uint32_t room) {
    size_t at = vpu_jh7110_status(out, room);
    if (at < room && fw.rc != KERR_NODEV) {
        at += kfmt_snprintf(out + at, room - at,
                            "firmware: %s (rc %d, fail 0x%x)\nfirmware_revision: %u\nfirmware_product: 0x%x version 0x%x "
                            "customer 0x%x\nstd_def0: 0x%x\nstd_def1: 0x%x\nfeatures: 0x%x\nstart_ms: %u\n",
                            fw.rc == KERR_OK ? "running" : "not running", fw.rc, fw.fail, fw.version, fw.product_name,
                            fw.product_version, fw.customer, fw.std_def0, fw.std_def1, fw.features, fw.took_ms);
    }
    return at < room ? (uint32_t)at : room;
}

/* "on" or "boot", from root. */
static int32_t written(const char *text, uint32_t n) {
    int rc;
    if (uspace_euid() != 0u) {
        return KERR_PERM;
    }
    if (n >= 4u && text[0] == 'b' && text[1] == 'o' && text[2] == 'o' && text[3] == 't') {
        rc = vpudev_boot();
    } else if (n >= 2u && text[0] == 'o' && text[1] == 'n') {
        rc = vpu_jh7110_on();
    } else {
        return KERR_INVAL;
    }
    return rc == KERR_OK ? (int32_t)n : KERR_IO;
}

void vpudev_install(const struct fdt *fdt) {
    vpu_jh7110_install(fdt);
    if (procfs_add("/proc/vpu", status) != KERR_OK || procfs_add_writer("/proc/vpu", written) != KERR_OK) {
        kprintf("vpu: /proc/vpu could not be registered\n");
    }
}
