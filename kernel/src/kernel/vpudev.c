#include "kernel/klock.h"
#include "kernel/vpudev.h"
#include "kernel/vpu_cmd.h"
#include "kernel/vpu_node.h"
#include "kernel/vpu_pictures.h"
#include "kernel/vpu_session.h"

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
#define FIO_LIMIT_NS 100000000ull

static struct dma_mem common; /* the firmware's code and scratch: one run, past the caches */
static struct vpu_firmware fw = {.rc = KERR_NODEV};

static void write_indirect(uint32_t address, uint32_t value) {
    vpu_wr(R_FIO_DATA, value);
    vpu_wr(R_FIO_CTRL, (address & 0xffffu) | FIO_WRITE);
    if (vpu_wait(R_FIO_CTRL, FIO_READY, FIO_READY, FIO_LIMIT_NS) != KERR_OK) {
        kprintf("vpu: indirect register 0x%x did not take its value\n", address);
    }
}

/* One megabyte of the code at `index` megabytes of the unit's processor's
 * own address space. */
static void remap_code_page(uint32_t code, uint32_t index) {
    vpu_wr(R_REMAP_CTRL, (1u << 31) | (index << 12) | (1u << 11) | ((REMAP_PAGE_BYTES >> 12) & 0x1ffu));
    vpu_wr(R_REMAP_VADDR, index * REMAP_PAGE_BYTES);
    vpu_wr(R_REMAP_PADDR, code + index * REMAP_PAGE_BYTES);
}

/* Where the code and scratch lie, and everything the firmware's start reads. */
static void describe_the_memory(uint32_t code) {
    vpu_wr(R_POWER_CONF, 0);
    for (uint32_t r = R_COMMAND; r < R_COMMAND_END; r += 4u) {
        vpu_wr(r, 0);
    }
    remap_code_page(code, 0);
    remap_code_page(code, 1);
    vpu_wr(R_CODE_BASE, code);
    vpu_wr(R_CODE_SIZE, CODE_BYTES);
    vpu_wr(R_CODE_PARAM, 0);
    vpu_wr(R_TEMP_BASE, code + CODE_BYTES);
    vpu_wr(R_TEMP_SIZE, TEMP_BYTES);
    vpu_wr(R_HW_OPTION, 0);
    write_indirect(F_BACKBONE_EXT_ADDR, 0);
    write_indirect(F_BACKBONE_AXI_PARAM, 0);
    vpu_wr(R_SEC_AXI_PARAM, 0);
    vpu_wr(R_VINT_ENABLE, VPU_INT_SEQ | VPU_INT_PICTURE | VPU_INT_STREAM_EMPTY);
    if ((vpu_rd(R_CONFIG0) & CONFIG0_BACKBONE) != 0) {
        write_indirect(F_BACKBONE_AXI_ID, 0);
    }
}

/* KERR_OK when the unit took the last command; its reason kept when not. */
static int the_command_was_taken(void) {
    return vpu_cmd_taken(&fw.fail);
}

static int start_the_firmware(void) {
    uint64_t from = timer_ns();
    int rc;
    vpu_wr(R_BUSY, 1);
    vpu_wr(R_COMMAND, COMMAND_INIT);
    vpu_wr(R_REMAP_CORE_START, 1);
    rc = vpu_wait_idle();
    fw.took_ms = (uint32_t)((timer_ns() - from) / 1000000ull);
    if (rc != KERR_OK) {
        kprintf("vpu: the firmware did not start (still busy after %u ms)\n", fw.took_ms);
        return rc;
    }
    return the_command_was_taken();
}

static int ask_who_it_is(void) {
    int rc = vpu_query(VPU_NO_INSTANCE, QUERY_WHO);
    rc = rc != KERR_OK ? rc : the_command_was_taken();
    if (rc != KERR_OK) {
        return rc;
    }
    fw.version = vpu_rd(R_RET_FW_VERSION);
    fw.product_name = vpu_rd(R_RET_PRODUCT_NAME);
    fw.product_version = vpu_rd(R_RET_PRODUCT_VERSION);
    fw.std_def0 = vpu_rd(R_RET_STD_DEF0), fw.std_def1 = vpu_rd(R_RET_STD_DEF1);
    fw.features = vpu_rd(R_RET_FEATURES);
    fw.customer = vpu_rd(R_RET_CUSTOMER);
    return KERR_OK;
}

#define COPY_STEP (64u << 10)

/* The firmware copied a piece at a time, others let in between: its memory is
 * past the caches, so a megabyte of it takes tens of milliseconds, and in
 * one hold of the kernel lock that was the longest hold of a browser's
 * start, 36 ms, at the first open of the unit after every boot (plan K4.2,
 * 2026-12-29). Nobody else touches the unit's memory before it is started. */
static void copy_letting_others_in(uint8_t *to, const uint8_t *from, uint32_t bytes) {
    for (uint32_t at = 0; at < bytes; at += COPY_STEP) {
        uint32_t n = bytes - at < COPY_STEP ? bytes - at : COPY_STEP;
        memcpy(to + at, from + at, n);
        klock_let_others_in_when_long();
    }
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
        copy_letting_others_in(common.cpu, file, size);
        dma_publish();
        *code = (uint32_t)dma_address(&common, 0);
    }
    kfree(file);
    return rc;
}

/* The power domain's settling time slept through, the kernel lock let go meanwhile. */
static void sleep_until(uint64_t ns) {
    (void)sched_sleep_until(ns);
}

/* The start itself, once at a time: its wait sleeps now, and a second opener
 * coming in meanwhile must not start the unit beside the first. */
static bool starting;

static int boot_once(void);

int vpudev_boot(void) {
    int rc;
    if (fw.rc == KERR_OK || starting) {
        return fw.rc == KERR_OK ? KERR_OK : KERR_BUSY;
    }
    starting = true;
    rc = boot_once();
    starting = false;
    return rc;
}

static int boot_once(void) {
    uint32_t code = 0;
    klock_tag(KLOCK_TAG_STEP + 0x150u); /* the unit's start, for a long hold's trail: power, firmware, start, questions */
    vpu_jh7110_set_wait(sleep_until);
    fw.rc = vpu_jh7110_on();
    klock_tag(KLOCK_TAG_STEP + 0x151u);
    fw.rc = fw.rc != KERR_OK ? fw.rc : load_the_firmware(&code);
    if (fw.rc != KERR_OK) {
        return fw.rc;
    }
    klock_tag(KLOCK_TAG_STEP + 0x152u);
    describe_the_memory(code);
    fw.rc = start_the_firmware();
    klock_tag(KLOCK_TAG_STEP + 0x153u);
    fw.rc = fw.rc != KERR_OK ? fw.rc : ask_who_it_is();
    klock_tag(KLOCK_TAG_STEP + 0x154u);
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
    if (at < room) {
        at += vpu_session_status(out + at, room - (uint32_t)at);
    }
    if (at < room) {
        at += vpu_pictures_status(out + at, room - (uint32_t)at);
    }
    if (at < room) {
        at += vpu_node_status(out + at, room - (uint32_t)at);
    }
    return at < room ? (uint32_t)at : room;
}

/* Whether what was written begins with `word`. */
static bool begins(const char *text, uint32_t n, const char *word) {
    uint32_t i = 0;
    while (word[i] != '\0' && i < n && text[i] == word[i]) {
        i++;
    }
    return word[i] == '\0';
}

/* "probe <path>": the firmware started, then a raw H.264 stream given to a
 * session up to its first shown frame, which says what the header held. "decode <path>": the same,
 * and every picture of it decoded and timed. "play <path>": decoded and put
 * on the screen at the film's pace. */
static int probe(const char *text, uint32_t n) {
    char path[PROCFS_WRITE_MAX];
    uint32_t len = 0, i = 0;
    bool decode = text[0] == 'd', play = text[1] == 'l';
    while (i < n && text[i] != ' ') {
        i++; /* past the word */
    }
    for (i++; i < n && text[i] != '\n' && text[i] != ' '; i++) {
        path[len++] = text[i];
    }
    path[len] = '\0';
    if (vpudev_boot() != KERR_OK) {
        return KERR_IO;
    }
    return vpu_pictures_run(path, decode || play ? 0u : 1u, play);
}

/* "on", "boot", "probe <path>", "decode <path>" or "play <path>", from root. */
static int32_t written(const char *text, uint32_t n) {
    int rc;
    if (uspace_euid() != 0u) {
        return KERR_PERM;
    }
    if (begins(text, n, "probe ") || begins(text, n, "decode ") || begins(text, n, "play ")) {
        rc = probe(text, n);
    } else if (begins(text, n, "boot")) {
        rc = vpudev_boot();
    } else if (begins(text, n, "on")) {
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
