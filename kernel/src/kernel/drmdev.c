/* drmdev — see drmdev.h. */
#include "kernel/drmdev.h"

#include <stddef.h>

#include "core/errno.h"
#include "kernel/chardev.h"
#include "kernel/mem.h"

#define DRM_MAJOR 226u
#define DRM_RENDER_MINOR 128u
#define DRM_REQUEST_TYPE ((uint32_t)'d')

static uint32_t clients;
static uint32_t next_id = 1;

/* `f->priv` is which node it is until the client takes its place. */
static int32_t drm_open(struct file *f) {
    const bool *primary = f->priv;
    struct drm_client *c = kzalloc(sizeof *c);
    if (c == NULL) {
        return KERR_NOMEM;
    }
    *c = (struct drm_client){.id = next_id++, .primary = *primary};
    f->priv = c;
    clients++;
    return KERR_OK;
}

static void drm_release(struct file *f) {
    kfree(f->priv);
    clients--;
}

static int32_t drm_ioctl(struct file *f, uint32_t request, virt_t arg) {
    (void)f;
    (void)arg;
    return (request >> 8 & 0xffu) == DRM_REQUEST_TYPE ? KERR_INVAL : KERR_NOTTY;
}

/* Events (page flips, vblanks) are the display's, and this device has none:
 * never readable, as a Linux client that asked for none sees. */
static uint32_t drm_poll(struct file *f) {
    (void)f;
    return 0;
}

static const struct file_ops drm_ops = {
    .open = drm_open,
    .release = drm_release,
    .ioctl = drm_ioctl,
    .poll = drm_poll,
};

int drmdev_install(void) {
    static bool primary = true, render = false;
    int rc = chardev_register(&(struct chardev){.path = "/dev/dri/card0",
                                                .ops = &drm_ops,
                                                .priv = &primary,
                                                .owner = {.mode = 0660u},
                                                .major = DRM_MAJOR,
                                                .minor = 0});
    return rc != KERR_OK ? rc
                         : chardev_register(&(struct chardev){.path = "/dev/dri/renderD128",
                                                              .ops = &drm_ops,
                                                              .priv = &render,
                                                              .owner = {.mode = 0660u},
                                                              .major = DRM_MAJOR,
                                                              .minor = DRM_RENDER_MINOR});
}

uint32_t drmdev_clients(void) {
    return clients;
}
