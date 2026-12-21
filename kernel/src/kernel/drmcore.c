#include "kernel/drmcore.h"

#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/drm_calls.h"
#include "kernel/drm_trace.h"
#include "kernel/synthfs.h"
#include "kernel/uspace.h"

#define IOC_IN 0x40000000u
#define IOC_OUT 0x80000000u

bool drmcore_is_drm(uint32_t code) {
    return DRM_IOC_TYPE(code) == (uint32_t)'d';
}

int32_t drmcore_run(uint32_t client_id, uint32_t known, uint32_t code, virt_t arg,
                    int32_t (*fn)(void *ctx, void *data), void *ctx) {
    uint64_t data[DRM_DATA_MAX / 8u] = {0};
    uint32_t size = DRM_IOC_SIZE(code);
    uint32_t in = (code & known & IOC_IN) != 0 ? size : 0;
    uint32_t out = (code & known & IOC_OUT) != 0 ? size : 0;
    void *before;
    int32_t rc;
    if (size > DRM_DATA_MAX) {
        return KERR_INVAL;
    }
    if (in != 0 && uspace_copy_in(data, arg, in) != KERR_OK) {
        return KERR_FAULT;
    }
    before = drm_trace_keep(data, in);
    uint64_t from = timer_ns();
    rc = fn(ctx, data);
    drm_calls_count(DRM_IOC_NR(code), timer_ns() - from);
    if (out != 0 && uspace_copy_out(arg, data, out) != KERR_OK) {
        rc = KERR_FAULT;
    }
    drm_trace_call(client_id, code, before, in, data, out, rc);
    return rc;
}

/* Gives the program as much of text as it has room for, and its length. */
static int32_t give_text(uint64_t *len, uint64_t to, const char *text) {
    uint32_t n = 0, give;
    while (text[n] != '\0') {
        n++;
    }
    give = *len < n ? (uint32_t)*len : n;
    *len = n;
    return give == 0 || to == 0 || uspace_copy_out(to, text, give) == KERR_OK ? KERR_OK : KERR_FAULT;
}

int32_t drmcore_version(void *data, int32_t major, const char *name, const char *date, const char *desc) {
    struct drm_version *v = data;
    int32_t rc;
    v->major = major;
    v->minor = 0;
    v->patch = 0;
    rc = give_text(&v->name_len, v->name, name);
    rc = rc != KERR_OK ? rc : give_text(&v->date_len, v->date, date);
    return rc != KERR_OK ? rc : give_text(&v->desc_len, v->desc, desc);
}

static uint32_t next_id = 1;

uint32_t drmcore_next_client_id(void) {
    return next_id++;
}

int drmcore_install_node(const char *path, const struct file_ops *ops, void *priv, uint32_t minor,
                         const struct device_owner *owner) {
    return chardev_register(
        &(struct chardev){.path = path, .ops = ops, .priv = priv, .owner = *owner, .major = DRM_MAJOR, .minor = minor});
}
