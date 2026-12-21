#include "kernel/kmsdev.h"

#include <stddef.h>

#include "core/errno.h"
#include "kernel/drm_syncobj.h"
#include "kernel/drmcore.h"
#include "kernel/file.h"
#include "kernel/kmsbuf.h"
#include "kernel/kmscommit.h"
#include "kernel/mem.h"
#include "kernel/procfs.h"
#include "kernel/synthfs.h"
#include "kernel/uspace.h"

#define CARD1_MINOR 1u

#define KMS_IOWR(nr, bytes) (0xc0000000u | (uint32_t)(bytes) << 16 | 0x6400u | (nr))
#define KMS_IOW(nr, bytes) (0x40000000u | (uint32_t)(bytes) << 16 | 0x6400u | (nr))
#define KMS_IO(nr) (0x6400u | (nr))

/* One open. */
struct kms_open {
    uint32_t id;
    struct kms_client caps;
    struct kms_buffers buffers;
    struct kms_commit_client commits;
};

static uint32_t clients;

static int32_t copy_out(uint64_t to, const void *from, uint32_t bytes) {
    return uspace_copy_out((virt_t)to, from, bytes) == KERR_OK ? KERR_OK : KERR_FAULT;
}

static const struct kms_io io = {copy_out};

/* What the display is, now, as commits left it. */
static struct kms_card now(void) {
    struct kms_card card = {0};
    kmscommit_card(&card);
    return card;
}

/* ── the requests ──────────────────────────────────────────────────────── */

static int32_t version(struct kms_open *o, void *data) {
    (void)o;
    return drmcore_version(data, 1, "dc8200", "0", "VeriSilicon DC8200 on the StarFive JH7110 (RIO)");
}

static int32_t get_cap(struct kms_open *o, void *data) {
    (void)o;
    return kms_get_cap(data);
}

static int32_t set_client_cap(struct kms_open *o, void *data) {
    int32_t rc = kms_set_client_cap(&o->caps, data);
    o->commits.atomic = o->caps.atomic;
    return rc;
}

static int32_t resources(struct kms_open *o, void *data) {
    struct kms_card card = now();
    uint32_t fbs[KMS_FBS_MAX];
    uint32_t n = kmsbuf_fb_ids(&o->buffers, fbs);
    return kms_get_resources(&card, fbs, n, data, &io);
}

static int32_t crtc(struct kms_open *o, void *data) {
    struct kms_card card = now();
    return kms_get_crtc(&card, &o->caps, data);
}

static int32_t encoder(struct kms_open *o, void *data) {
    struct kms_card card = now();
    (void)o;
    return kms_get_encoder(&card, data);
}

static int32_t connector(struct kms_open *o, void *data) {
    struct kms_card card = now();
    return kms_get_connector(&card, &o->caps, data, &io);
}

static int32_t property(struct kms_open *o, void *data) {
    (void)o;
    return kms_get_property(data, &io);
}

/* drm_mode_get_blob: a client's blob, or one of the card's. */
struct get_blob {
    uint32_t blob_id, length;
    uint64_t data;
};

static int32_t blob(struct kms_open *o, void *data) {
    struct get_blob *b = data;
    struct kms_card card = now();
    int32_t rc = kmscommit_blob(b->blob_id, b->data, &b->length);
    (void)o;
    return rc != KERR_NOENT ? rc : kms_get_blob(&card, data, &io);
}

static int32_t plane_resources(struct kms_open *o, void *data) {
    return kms_get_plane_resources(&o->caps, data, &io);
}

static int32_t plane(struct kms_open *o, void *data) {
    struct kms_card card = now();
    (void)o;
    return kms_get_plane(&card, data, &io);
}

static int32_t object_properties(struct kms_open *o, void *data) {
    struct kms_card card = now();
    return kms_obj_get_properties(&card, &o->caps, data, &io);
}

/* The buffers' requests, each on the client's buffers (kernel/kmsbuf.h). */
static int32_t create_dumb(struct kms_open *o, void *data) {
    return kmsbuf_create_dumb(&o->buffers, data);
}

static int32_t map_dumb(struct kms_open *o, void *data) {
    return kmsbuf_map_dumb(&o->buffers, data);
}

static int32_t destroy_dumb(struct kms_open *o, void *data) {
    return kmsbuf_destroy_dumb(&o->buffers, data);
}

static int32_t gem_close(struct kms_open *o, void *data) {
    return kmsbuf_gem_close(&o->buffers, data);
}

static int32_t addfb(struct kms_open *o, void *data) {
    return kmsbuf_addfb(&o->buffers, data);
}

static int32_t addfb2(struct kms_open *o, void *data) {
    return kmsbuf_addfb2(&o->buffers, data);
}

static int32_t rmfb(struct kms_open *o, void *data) {
    uint32_t id = *(const uint32_t *)data;
    int32_t rc = kmsbuf_rmfb(&o->buffers, data);
    if (rc == KERR_OK) {
        kmscommit_fb_removed(id);
    }
    return rc;
}

/* Commits, master and blobs (kernel/kmscommit.h). */
static int32_t atomic(struct kms_open *o, void *data) {
    return kmscommit_atomic(&o->commits, data);
}

static int32_t page_flip(struct kms_open *o, void *data) {
    return kmscommit_page_flip(&o->commits, data);
}

static int32_t setcrtc(struct kms_open *o, void *data) {
    return kmscommit_setcrtc(&o->commits, data);
}

static int32_t set_master(struct kms_open *o, void *data) {
    (void)data;
    return kmscommit_set_master(&o->commits);
}

static int32_t drop_master(struct kms_open *o, void *data) {
    (void)data;
    return kmscommit_drop_master(&o->commits);
}

static int32_t create_blob(struct kms_open *o, void *data) {
    return kmscommit_create_blob(&o->commits, data);
}

static int32_t destroy_blob(struct kms_open *o, void *data) {
    return kmscommit_destroy_blob(&o->commits, data);
}

static int32_t handle_to_fd(struct kms_open *o, void *data) {
    return kmsbuf_handle_to_fd(&o->buffers, data);
}

static int32_t fd_to_handle(struct kms_open *o, void *data) {
    return kmsbuf_fd_to_handle(&o->buffers, data);
}

struct kms_request {
    uint32_t code; /* Linux's number, size and direction */
    int32_t (*fn)(struct kms_open *o, void *data);
};

static const struct kms_request requests[] = {
    {KMS_IOWR(0x00, sizeof(struct drm_version)), version},
    {KMS_IOWR(0x0c, 16), get_cap},
    {KMS_IOW(0x0d, 16), set_client_cap},
    {KMS_IOWR(0xa0, 64), resources},
    {KMS_IOWR(0xa1, 104), crtc},
    {KMS_IOWR(0xa6, 20), encoder},
    {KMS_IOWR(0xa7, 80), connector},
    {KMS_IOWR(0xaa, 64), property},
    {KMS_IOWR(0xac, 16), blob},
    {KMS_IOWR(0xb5, 16), plane_resources},
    {KMS_IOWR(0xb6, 32), plane},
    {KMS_IOWR(0xb9, 32), object_properties},
    {KMS_IOW(0x09, 8), gem_close},
    {KMS_IOWR(0x2d, 12), handle_to_fd},
    {KMS_IOWR(0x2e, 12), fd_to_handle},
    {KMS_IOWR(0xae, sizeof(struct kmsfb_cmd)), addfb},
    {KMS_IOWR(0xaf, 4), rmfb},
    {KMS_IOWR(0xb2, sizeof(struct kmsfb_dumb)), create_dumb},
    {KMS_IOWR(0xb3, 16), map_dumb},
    {KMS_IOWR(0xb4, 4), destroy_dumb},
    {KMS_IOWR(0xb8, sizeof(struct kmsfb_cmd2)), addfb2},
    {KMS_IO(0x1e), set_master},
    {KMS_IO(0x1f), drop_master},
    {KMS_IOWR(0xa2, 104), setcrtc},
    {KMS_IOWR(0xb0, 24), page_flip},
    {KMS_IOWR(0xbc, 56), atomic},
    {KMS_IOWR(0xbd, 16), create_blob},
    {KMS_IOWR(0xbe, 4), destroy_blob},
};

static const struct kms_request *find_request(uint32_t nr) {
    for (uint32_t i = 0; i < sizeof requests / sizeof requests[0]; i++) {
        if (DRM_IOC_NR(requests[i].code) == nr) {
            return &requests[i];
        }
    }
    return NULL;
}

/* A request and who asks, for drmcore_run. */
struct asking {
    struct kms_open *o;
    const struct kms_request *r;
};

static int32_t run(void *ctx, void *data) {
    const struct asking *a = ctx;
    return a->r->fn(a->o, data);
}

/* ── the node ──────────────────────────────────────────────────────────── */

static int32_t card_open(struct file *f) {
    struct kms_open *o = kzalloc(sizeof *o);
    if (o == NULL) {
        return KERR_NOMEM;
    }
    o->id = drmcore_next_client_id();
    kmsbuf_init(&o->buffers);
    kmscommit_open(&o->commits, f, &o->buffers);
    f->priv = o;
    clients++;
    return KERR_OK;
}

static void card_release(struct file *f) {
    struct kms_open *o = f->priv;
    uint32_t fbs[KMS_FBS_MAX];
    uint32_t n = kmsbuf_fb_ids(&o->buffers, fbs);
    for (uint32_t i = 0; i < n; i++) {
        kmscommit_fb_removed(fbs[i]); /* its pictures off the plane */
    }
    kmscommit_close(&o->commits);
    kmsbuf_drop_all(&o->buffers);
    kfree(o);
    clients--;
}

static int32_t card_ioctl(struct file *f, uint32_t code, virt_t arg) {
    struct asking a = {f->priv, NULL};
    if (!drmcore_is_drm(code)) {
        return KERR_NOTTY;
    }
    a.r = find_request(DRM_IOC_NR(code));
    return a.r == NULL ? KERR_INVAL : drmcore_run(a.o->id, a.r->code, code, arg, run, &a);
}

/* Events: readable while one waits. */
static uint32_t card_poll(struct file *f) {
    const struct kms_open *o = f->priv;
    return kmscommit_readable(&o->commits) ? EPOLLIN : 0u;
}

static int32_t card_read(struct file *f, void *buf, uint32_t n) {
    struct kms_open *o = f->priv;
    return kmscommit_read(&o->commits, buf, n, (f->flags & O_NONBLOCK) != 0u);
}

/* `mmap` of a dumb buffer, at the offset MAP_DUMB gave. */
static struct area *card_map_area(struct file *f, uint64_t offset, uint64_t *inside) {
    const struct kms_open *o = f->priv;
    *inside = 0;
    return kmsbuf_area_at(&o->buffers, offset);
}

static const struct file_ops card_ops = {
    .open = card_open,
    .release = card_release,
    .ioctl = card_ioctl,
    .poll = card_poll,
    .read = card_read,
    .map_area = card_map_area,
};

/* ── /sys ───────────────────────────────────────────────────────────────── */

static uint32_t text_file(char *out, uint32_t room, const char *text) {
    uint32_t n = 0;
    for (; text[n] != '\0' && n < room; n++) {
        out[n] = text[n];
    }
    return n;
}

/* What libdrm reads to find the device behind the node. */
static uint32_t uevent_file(char *out, uint32_t room) {
    return text_file(out, room,
                     "DRIVER=dc8200\nOF_NAME=display-controller\nOF_FULLNAME=/soc/display-controller@29400000\n"
                     "OF_COMPATIBLE_0=starfive,jh7110-dc8200\nOF_COMPATIBLE_N=1\n"
                     "MODALIAS=of:Ndisplay-controllerT(null)Cstarfive,jh7110-dc8200\n");
}

static uint32_t subsystem_link(char *out, uint32_t room) {
    return text_file(out, room, "../../../../bus/platform");
}

static uint32_t card_number(char *out, uint32_t room) {
    return text_file(out, room, "226:1\n");
}

static int install_sys_files(void) {
    int rc = procfs_add("/sys/dev/char/226:1/device/uevent", uevent_file);
    rc = rc != KERR_OK ? rc : procfs_add_link("/sys/dev/char/226:1/device/subsystem", subsystem_link);
    return rc != KERR_OK ? rc : procfs_add("/sys/dev/char/226:1/device/drm/card1/dev", card_number);
}

int kmsdev_install(const struct kms_display_ports *display, const struct device_owner *owner) {
    int rc = install_sys_files();
    drm_syncobj_install(); /* fences' memory: the commits' out fences need it with or without the GPU */
    rc = rc != KERR_OK ? rc : kmscommit_install(display);
    rc = rc != KERR_OK ? rc : procfs_add("/proc/kms", kmscommit_status);
    return rc != KERR_OK ? rc : drmcore_install_node("/dev/dri/card1", &card_ops, NULL, CARD1_MINOR, owner);
}

uint32_t kmsdev_clients(void) {
    return clients;
}

bool kmsdev_owns(const void *f) {
    return f != NULL && ((const struct file *)f)->ops == &card_ops;
}
