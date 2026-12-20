/* drmdev — see drmdev.h. */
#include "kernel/drmdev.h"

#include <stddef.h>

#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/drm_syncobj.h"
#include "kernel/drm_trace.h"
#include "kernel/mem.h"
#include "kernel/procfs.h"
#include "kernel/pvr_bo.h"
#include "kernel/pvr_ctx.h"
#include "kernel/pvr_freelist.h"
#include "kernel/pvr_prime.h"
#include "kernel/pvr_query.h"
#include "kernel/pvr_submit.h"
#include "kernel/pvr_target.h"
#include "kernel/pvr_vmctx.h"
#include "kernel/pvrdev.h"
#include "kernel/uspace.h"

#define DRM_MAJOR 226u
#define DRM_RENDER_MINOR 128u
#define DRM_DATA_MAX 256u /* the largest request of the driver is 136 bytes */

#define IOC_NR(code) ((code)&0xffu)
#define IOC_TYPE(code) ((code) >> 8 & 0xffu)
#define IOC_SIZE(code) ((code) >> 16 & 0x3fffu)
#define IOC_IN 0x40000000u
#define IOC_OUT 0x80000000u

/* ── the requests every device has ──────────────────────────────────────── */

struct drm_version {
    int32_t major, minor, patch;
    uint32_t pad;
    uint64_t name_len, name;
    uint64_t date_len, date;
    uint64_t desc_len, desc;
};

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

/* The names are the Linux driver's, which Mesa looks for. */
static int32_t get_version(struct drm_client *c, void *data) {
    struct drm_version *v = data;
    int32_t rc;
    (void)c;
    v->major = 1;
    v->minor = 0;
    v->patch = 0;
    rc = give_text(&v->name_len, v->name, "powervr");
    rc = rc != KERR_OK ? rc : give_text(&v->date_len, v->date, "0");
    return rc != KERR_OK ? rc
                         : give_text(&v->desc_len, v->desc,
                                     "Imagination PowerVR (Series 6 and later) & IMG Graphics");
}

struct drm_get_cap {
    uint64_t capability, value;
};

#define CAP_PRIME 0x05u
#define PRIME_IMPORT 1u
#define PRIME_EXPORT 2u
#define CAP_TIMESTAMP_MONOTONIC 0x06u
#define CAP_SYNCOBJ 0x13u
#define CAP_SYNCOBJ_TIMELINE 0x14u

static int32_t get_cap(struct drm_client *c, void *data) {
    struct drm_get_cap *cap = data;
    (void)c;
    cap->value = 0;
    switch (cap->capability) {
    case CAP_PRIME:
        cap->value = PRIME_IMPORT | PRIME_EXPORT;
        return KERR_OK;
    case CAP_TIMESTAMP_MONOTONIC:
    case CAP_SYNCOBJ:
    case CAP_SYNCOBJ_TIMELINE:
        cap->value = 1;
        return KERR_OK;
    default:
        return KERR_NOTSUP; /* the others are a display's */
    }
}

struct drm_mode_resources {
    uint64_t lists[4];
    uint32_t counts[4];
    uint32_t sizes[4];
};

/* Mesa asks every card whether it is a display. */
static int32_t no_display(struct drm_client *c, void *data) {
    (void)c;
    (void)data;
    return KERR_NOTSUP;
}

static const struct drm_request requests[] = {
    {DRM_IOWR(0x00, struct drm_version), true, get_version},
    {DRM_IOWR(0x0c, struct drm_get_cap), true, get_cap},
    {DRM_IOWR(0xa0, struct drm_mode_resources), false, no_display},
};

static const struct drm_request *find_request(uint32_t nr) {
    const struct drm_request *r;
    for (uint32_t i = 0; i < sizeof requests / sizeof requests[0]; i++) {
        if (IOC_NR(requests[i].code) == nr) {
            return &requests[i];
        }
    }
    r = pvr_query_request(nr);
    r = r != NULL ? r : pvr_bo_request(nr);
    r = r != NULL ? r : pvr_prime_request(nr);
    r = r != NULL ? r : pvr_vmctx_request(nr);
    r = r != NULL ? r : pvr_ctx_request(nr);
    r = r != NULL ? r : pvr_freelist_request(nr);
    r = r != NULL ? r : pvr_target_request(nr);
    r = r != NULL ? r : pvr_submit_request(nr);
    return r != NULL ? r : drm_syncobj_request(nr);
}

/* ── the nodes ──────────────────────────────────────────────────────────── */

static uint32_t clients;
static struct drm_client *first_client;
static uint32_t next_id = 1;

/* `f->priv` is which node it is until the client takes its place. */
static int32_t drm_open(struct file *f) {
    const bool *primary = f->priv;
    struct drm_client *c = kzalloc(sizeof *c);
    if (c == NULL) {
        return KERR_NOMEM;
    }
    c->id = next_id++;
    c->primary = *primary;
    (void)handles_init(&c->syncobjs, c->syncobj_slots, c->syncobj_generations, DRM_SYNCOBJ_SLOT_BITS);
    (void)handles_init(&c->buffers, c->buffer_slots, c->buffer_generations, DRM_BUFFER_SLOT_BITS);
    (void)handles_init(&c->vms, c->vm_slots, c->vm_generations, DRM_VM_SLOT_BITS);
    (void)handles_init(&c->contexts, c->context_slots, c->context_generations, DRM_CONTEXT_SLOT_BITS);
    (void)handles_init(&c->freelists, c->freelist_slots, c->freelist_generations, DRM_FREELIST_SLOT_BITS);
    (void)handles_init(&c->targets, c->target_slots, c->target_generations, DRM_TARGET_SLOT_BITS);
    c->next = first_client;
    first_client = c;
    f->priv = c;
    clients++;
    pvrdev_wanted();
    return KERR_OK;
}

struct drm_client *drmdev_first_client(void) {
    return first_client;
}

static void forget_client(const struct drm_client *c) {
    struct drm_client **link = &first_client;
    while (*link != c) {
        link = &(*link)->next;
    }
    *link = c->next;
    clients--;
}

static void drm_release(struct file *f) {
    drm_syncobj_drop_all(f->priv);
    pvr_ctx_drop_all(f->priv);
    pvr_target_drop_all(f->priv);
    pvr_freelist_drop_all(f->priv);
    pvr_vmctx_drop_all(f->priv);
    pvr_bo_drop_all(f->priv);
    forget_client(f->priv);
    kfree(f->priv);
}

/* The sizes may differ: a program older or newer than this kernel knows a
 * shorter or a longer structure. What it does not give is zero, and what it
 * has no room for is not returned. */
static int32_t run_request(struct drm_client *c, const struct drm_request *r, uint32_t code,
                           virt_t arg) {
    uint64_t data[DRM_DATA_MAX / 8u] = {0};
    uint32_t size = IOC_SIZE(code);
    uint32_t in = (code & r->code & IOC_IN) != 0 ? size : 0;
    uint32_t out = (code & r->code & IOC_OUT) != 0 ? size : 0;
    void *before;
    int32_t rc;
    if (size > DRM_DATA_MAX) {
        return KERR_INVAL;
    }
    if (in != 0 && uspace_copy_in(data, arg, in) != KERR_OK) {
        return KERR_FAULT;
    }
    before = drm_trace_keep(data, in);
    rc = !r->render && !c->primary ? KERR_ACCES : r->fn(c, data);
    if (out != 0 && uspace_copy_out(arg, data, out) != KERR_OK) {
        rc = KERR_FAULT;
    }
    drm_trace_call(c, code, before, in, data, out, rc);
    return rc;
}

static int32_t drm_ioctl(struct file *f, uint32_t code, virt_t arg) {
    const struct drm_request *r;
    if (IOC_TYPE(code) != (uint32_t)'d') {
        return KERR_NOTTY;
    }
    r = find_request(IOC_NR(code));
    return r == NULL ? KERR_INVAL : run_request(f->priv, r, code, arg);
}

/* Events (page flips, vblanks) are the display's, and this device has none:
 * never readable, as a Linux client that asked for none sees. */
static uint32_t drm_poll(struct file *f) {
    (void)f;
    return 0;
}

static struct area *drm_map_area(struct file *f, uint64_t offset, uint64_t *inside) {
    *inside = 0;
    return pvr_bo_at(f->priv, offset);
}

static const struct file_ops drm_ops = {
    .open = drm_open,
    .release = drm_release,
    .ioctl = drm_ioctl,
    .poll = drm_poll,
    .map_area = drm_map_area,
};

/* ── /sys ───────────────────────────────────────────────────────────────── */

static uint32_t text_file(char *out, uint32_t room, const char *text) {
    uint32_t n = 0;
    for (; text[n] != '\0' && n < room; n++) {
        out[n] = text[n];
    }
    return n;
}

/* As Linux writes it for this board's GPU: libdrm reads the compatibles. */
static uint32_t uevent_file(char *out, uint32_t room) {
    return text_file(out, room,
                     "DRIVER=powervr\nOF_NAME=gpu\nOF_FULLNAME=/soc/gpu@18000000\n"
                     "OF_COMPATIBLE_0=starfive,jh7110-gpu\nOF_COMPATIBLE_1=img,img-bxe-4-32\n"
                     "OF_COMPATIBLE_2=img,img-rogue\nOF_COMPATIBLE_N=3\n"
                     "MODALIAS=of:NgpuT(null)Cstarfive,jh7110-gpuCimg,img-bxe-4-32Cimg,img-rogue\n");
}

static uint32_t subsystem_link(char *out, uint32_t room) {
    return text_file(out, room, "../../../../bus/platform");
}

static uint32_t card_number(char *out, uint32_t room) {
    return text_file(out, room, "226:0\n");
}

static uint32_t render_number(char *out, uint32_t room) {
    return text_file(out, room, "226:128\n");
}

/* What libdrm reads to find the device behind a node (mesa-files.txt). The
 * `drm` directory must be there; on Linux the cards are in it. */
static int install_sys_files(void) {
    static const struct {
        const char *path;
        procfs_fn fn;
        bool link;
    } files[] = {
        {"/sys/dev/char/226:0/device/uevent", uevent_file, false},
        {"/sys/dev/char/226:0/device/subsystem", subsystem_link, true},
        {"/sys/dev/char/226:0/device/drm/card0/dev", card_number, false},
        {"/sys/dev/char/226:0/device/drm/renderD128/dev", render_number, false},
        {"/sys/dev/char/226:128/device/uevent", uevent_file, false},
        {"/sys/dev/char/226:128/device/subsystem", subsystem_link, true},
        {"/sys/dev/char/226:128/device/drm/card0/dev", card_number, false},
        {"/sys/dev/char/226:128/device/drm/renderD128/dev", render_number, false},
    };
    int rc = KERR_OK;
    for (uint32_t i = 0; rc == KERR_OK && i < sizeof files / sizeof files[0]; i++) {
        rc = files[i].link ? procfs_add_link(files[i].path, files[i].fn)
                           : procfs_add(files[i].path, files[i].fn);
    }
    return rc;
}

static int install_node(const char *path, const bool *primary, uint32_t minor) {
    return chardev_register(&(struct chardev){.path = path,
                                              .ops = &drm_ops,
                                              .priv = (void *)(uintptr_t)primary,
                                              .owner = {.mode = 0660u},
                                              .major = DRM_MAJOR,
                                              .minor = minor});
}

int drmdev_install(void) {
    static const bool primary = true, render = false;
    int rc = install_sys_files();
    drm_syncobj_install();
    rc = rc != KERR_OK ? rc : drm_trace_install();
    rc = rc != KERR_OK ? rc : install_node("/dev/dri/card0", &primary, 0);
    return rc != KERR_OK ? rc : install_node("/dev/dri/renderD128", &render, DRM_RENDER_MINOR);
}

uint32_t drmdev_clients(void) {
    return clients;
}
