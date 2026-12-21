/* kmscommit — the display card's commits, events, master and blobs (plan
 * E2.9, docs/gpu/display-plan.md §4).
 *
 * The card has one state (core/kmsatomic.h). The first open is master, as on
 * Linux, and only the master commits (EACCES otherwise); masters change by
 * DROP_MASTER and SET_MASTER. A commit is checked whole on a copy, then the
 * picture it names is given to the controller, which takes it at the next
 * vsync: the console's (/dev/fb0), a client's framebuffer (its buffer held
 * while shown), or a black frame while the CRTC is off or the plane has
 * nothing. A kernel thread watches for the controller to take it, then sends
 * the commit's event (read from the card, `poll` readable), signals its out
 * fence (kernel/syncfile.h) and lets the old picture go. When the last client
 * closes — a program killed among them — the console is shown again, as
 * Linux's fbdev emulation does.
 *
 * Limits, by design and said so: the display runs one mode (minikern.hdmi=),
 * so a commit may not change it; the plane neither scales nor moves; flips
 * are not asynchronous. A plug or a restore after hibernation shows the
 * console again until the next commit. */
#ifndef MINIKERN_KERNEL_KMSCOMMIT_H
#define MINIKERN_KERNEL_KMSCOMMIT_H

#include <stdbool.h>
#include <stdint.h>

#include "core/kms.h"
#include "core/types.h"

struct file;
struct kms_buffers;

#define KMS_EVENTS_MAX 16u

/* drm_event_vblank. */
struct kms_event {
    uint32_t type, length;
    uint64_t user_data;
    uint32_t tv_sec, tv_usec, sequence, crtc_id;
};

/* What one open holds of commits. */
struct kms_commit_client {
    struct file *file;
    struct kms_buffers *buffers;
    bool atomic;     /* the ATOMIC client cap */
    bool was_master; /* may take master back by SET_MASTER */
    struct kms_event events[KMS_EVENTS_MAX];
    uint32_t head, count;
};

/* What the card needs of the display: the composition root's (the display
 * driver's). */
struct kms_display_ports {
    void (*snapshot)(struct kms_card *out);
    int (*show)(phys_t fb, uint32_t stride);
    void (*console)(phys_t *fb, uint32_t *stride);
    bool (*flip_pending)(void);
    void (*vsyncs)(uint64_t *count, uint64_t *last_ns);
};

/* Starts the flip watcher. */
int kmscommit_install(const struct kms_display_ports *ports);

/* An open (master when there is none) and its close. */
void kmscommit_open(struct kms_commit_client *c, struct file *f, struct kms_buffers *b);
void kmscommit_close(struct kms_commit_client *c);

/* The requests. */
int32_t kmscommit_atomic(struct kms_commit_client *c, void *data);
int32_t kmscommit_page_flip(struct kms_commit_client *c, void *data);
int32_t kmscommit_setcrtc(struct kms_commit_client *c, void *data);
int32_t kmscommit_set_master(struct kms_commit_client *c);
int32_t kmscommit_drop_master(struct kms_commit_client *c);
int32_t kmscommit_create_blob(struct kms_commit_client *c, void *data);
int32_t kmscommit_destroy_blob(struct kms_commit_client *c, void *data);

/* A client's blob by id for GETPROPBLOB: copied to the program when
 * `*length` is its length exactly; its length always. KERR_NOENT for no such
 * blob. */
int32_t kmscommit_blob(uint32_t id, uint64_t to, uint32_t *length);

/* The same into kernel memory (`*length` room), for a commit's MODE_ID. */
int32_t kmscommit_blob_bytes(uint32_t id, void *out, uint32_t *length);

/* Every blob a client made, gone with it. */
void kmscommit_drop_blobs(const struct kms_commit_client *c);

/* A framebuffer is gone (RMFB, or its client closed): off the plane. */
void kmscommit_fb_removed(uint32_t id);

/* Events: read whole ones into `buf` (`n` bytes), waiting unless
 * `nonblock`; and whether one waits. */
int32_t kmscommit_read(struct kms_commit_client *c, void *buf, uint32_t n, bool nonblock);
bool kmscommit_readable(const struct kms_commit_client *c);

/* `/proc/kms`: commits, flips taken, events sent, whether a master is
 * there, and what the controller shows. */
uint32_t kmscommit_status(char *out, uint32_t room);

/* The display now, as commits left it (GET requests). */
void kmscommit_card(struct kms_card *out);

#endif
