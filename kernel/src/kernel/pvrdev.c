/* pvrdev — see pvrdev.h. */
#include "kernel/pvrdev.h"

#include <stddef.h>
#include <stdint.h>

#include "core/errno.h"
#include "drivers/pvr/pvr_gpu.h"
#include "drivers/pvr/pvr_kdl.h"
#include "drivers/pvr/pvr_power.h"
#include "drivers/pvr/pvr_regs.h"
#include "kernel/chardev.h"
#include "kernel/mem.h"
#include "kernel/sched.h"
#include "kernel/uspace.h"
#include "kernel/xfsmount.h"
#include "lib/kfmt.h"

#define LINE_ROOM 160u

#define FIRMWARE_DIRECTORY "/lib/firmware/" /* where Linux looks */

static struct fdt tree;

static int read_firmware(const char *name, uint8_t **data, uint32_t *size) {
    char path[96];
    (void)kfmt_snprintf(path, sizeof path, FIRMWARE_DIRECTORY "%s", name);
    return xfsmount_read_file(path, PVR_FWIMAGE_MAX_BYTES, data, size);
}

static void drop_firmware(uint8_t *data) {
    kfree(data);
}

static void sleep_until(uint64_t ns) {
    (void)sched_sleep_until(ns);
}

static const struct pvr_ports ports = {
    .firmware = read_firmware, .drop = drop_firmware, .sleep_until = sleep_until};

/* One open: which line comes next, 0 for the state. */
static int32_t gpu_open(struct file *f) {
    f->priv = kzalloc(sizeof(uint32_t));
    return f->priv == NULL ? KERR_NOMEM : KERR_OK;
}

static void gpu_release(struct file *f) {
    kfree(f->priv);
}

static uint32_t state_line(char *out) {
    const struct pvr_gpu *g = pvr_gpu();
    return (uint32_t)kfmt_snprintf(out, LINE_ROOM, "# up=%u core=%u.%u.%u.%u core_hz=%llu lost=%u\n",
                                   g->up ? 1u : 0u, PVR_BVNC_PART(g->bvnc, 0), PVR_BVNC_PART(g->bvnc, 1),
                                   PVR_BVNC_PART(g->bvnc, 2), PVR_BVNC_PART(g->bvnc, 3),
                                   (unsigned long long)pvr_core_hz(), pvr_regs_lost());
}

/* Whole lines, as many as there is room for; KERR_INVAL for less than one. */
static int32_t gpu_read(struct file *f, void *buf, uint32_t n) {
    uint32_t *next = f->priv, given = 0;
    char line[LINE_ROOM];
    while (n - given >= LINE_ROOM) {
        uint32_t len = *next == 0 ? state_line(line) : pvr_regs_line(*next - 1u, line, sizeof line);
        if (len == 0) {
            break;
        }
        if (uspace_copy_out((virt_t)(uintptr_t)buf + given, line, len) != KERR_OK) {
            return KERR_FAULT;
        }
        given += len;
        (*next)++;
    }
    return n != 0 && n < LINE_ROOM ? KERR_INVAL : (int32_t)given;
}

/* The first character is the command; a shell adds a newline. */
static int32_t gpu_write(struct file *f, const void *buf, uint32_t n) {
    char command = '\0';
    int rc = KERR_OK;
    (void)f;
    if (n == 0 || uspace_copy_in(&command, (virt_t)(uintptr_t)buf, 1) != KERR_OK) {
        return n == 0 ? 0 : KERR_FAULT;
    }
    switch (command) {
    case '0':
        rc = pvr_gpu_stop();
        break;
    case '1':
        pvr_regs_forget();
        rc = pvr_gpu_start(&tree, &ports);
        break;
    default:
        rc = KERR_INVAL;
    }
    return rc != KERR_OK ? rc : (int32_t)n;
}

static const struct file_ops gpu_ops = {
    .open = gpu_open,
    .release = gpu_release,
    .read = gpu_read,
    .write = gpu_write,
};

int pvrdev_install(const struct fdt *fdt) {
    tree = *fdt;
    pvr_kdl_install();
    return chardev_register(&(struct chardev){.path = "/dev/rio-gpu",
                                              .ops = &gpu_ops,
                                              .owner = {.mode = 0600u},
                                              .major = 240u, /* Linux's "local/experimental" */
                                              .minor = 2});
}
