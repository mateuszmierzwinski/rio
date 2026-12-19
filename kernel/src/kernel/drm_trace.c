/* drm_trace — see drm_trace.h. */
#include "kernel/drm_trace.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/console.h"
#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/drmdev.h"
#include "kernel/mem.h"
#include "kernel/uspace.h"
#include "lib/kfmt.h"

/* About 5,000 requests: the ladder's triangle makes 500. Kept from its
 * start; what comes after it is full is counted. */
#define TRACE_BYTES (1u << 20)
#define LINE_ROOM 2200u /* 256 bytes each way at four characters, and the rest */

static struct {
    char *text; /* NULL: never asked for */
    uint32_t used;
    uint32_t lost;
    bool on;
} trace;

void *drm_trace_keep(const void *data, uint32_t bytes) {
    uint8_t *copy = trace.on ? kmalloc(bytes + 1u) : NULL; /* never 0 bytes */
    for (uint32_t i = 0; copy != NULL && i < bytes; i++) {
        copy[i] = ((const uint8_t *)data)[i];
    }
    return copy;
}

static void add(const char *s) {
    while (*s != '\0') {
        trace.text[trace.used++] = *s++;
    }
}

static void add_bytes(const uint8_t *p, uint32_t n) {
    static const char hex[] = "0123456789abcdef";
    add("\"");
    for (uint32_t i = 0; i < n; i++) {
        const char one[] = {'\\', 'x', hex[p[i] >> 4], hex[p[i] & 15u], '\0'};
        add(one);
    }
    add("\"");
}

void drm_trace_call(const struct drm_client *c, uint32_t code, void *before, uint32_t in,
                    const void *after, uint32_t out, int32_t rc) {
    char part[48];
    if (before == NULL) {
        return;
    }
    if (!trace.on || TRACE_BYTES - trace.used < LINE_ROOM) {
        trace.lost += trace.on ? 1u : 0u;
        kfree(before);
        return;
    }
    (void)kfmt_snprintf(part, sizeof part, "ioctl(%u, 0x%08x, ", c->id, code);
    add(part);
    add_bytes(before, in);
    if (out != 0) {
        add(" => ");
        add_bytes(after, out);
    }
    (void)kfmt_snprintf(part, sizeof part, ") = %d\n", rc);
    add(part);
    kfree(before);
}

/* ── the node ───────────────────────────────────────────────────────────── */

/* `f->priv` is how far this open has read. */
static int32_t trace_open(struct file *f) {
    f->priv = kzalloc(sizeof(uint32_t));
    return f->priv == NULL ? KERR_NOMEM : KERR_OK;
}

static void trace_release(struct file *f) {
    kfree(f->priv);
}

static int32_t trace_read(struct file *f, void *buf, uint32_t n) {
    uint32_t *at = f->priv;
    uint32_t left = *at < trace.used ? trace.used - *at : 0, give = n < left ? n : left;
    if (give != 0 && uspace_copy_out((virt_t)(uintptr_t)buf, trace.text + *at, give) != KERR_OK) {
        return KERR_FAULT;
    }
    *at += give;
    return (int32_t)give;
}

/* The first character is the command; a shell adds a newline. */
static int32_t trace_write(struct file *f, const void *buf, uint32_t n) {
    char command = '\0';
    (void)f;
    if (n == 0 || uspace_copy_in(&command, (virt_t)(uintptr_t)buf, 1) != KERR_OK) {
        return n == 0 ? 0 : KERR_FAULT;
    }
    if (command != '0' && command != '1') {
        return KERR_INVAL;
    }
    if (command == '1' && trace.text == NULL) {
        trace.text = kmalloc(TRACE_BYTES);
    }
    trace.on = command == '1' && trace.text != NULL;
    trace.used = trace.on ? 0 : trace.used;
    trace.lost = trace.on ? 0 : trace.lost;
    if (command == '0' && trace.lost != 0) {
        kprintf("drm: the trace was full: %u requests are not in it\n", trace.lost);
    }
    return command == '1' && !trace.on ? KERR_NOMEM : (int32_t)n;
}

static const struct file_ops trace_ops = {
    .open = trace_open,
    .release = trace_release,
    .read = trace_read,
    .write = trace_write,
};

int drm_trace_install(void) {
    return chardev_register(&(struct chardev){.path = "/dev/rio-drmtrace",
                                              .ops = &trace_ops,
                                              .owner = {.mode = 0600u},
                                              .major = 240u, /* Linux's "local/experimental" */
                                              .minor = 1});
}
