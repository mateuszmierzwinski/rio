#include "kernel/kmscommit.h"

#include <stddef.h>

#include "arch/riscv/timer.h"
#include "core/errno.h"
#include "core/kmsatomic.h"
#include "kernel/chardev.h"
#include "kernel/kmsbuf.h"
#include "kernel/pvr_bo.h"
#include "kernel/sched.h"
#include "kernel/syncfile.h"
#include "kernel/uspace.h"
#include "kernel/kmstiming.h"
#include "lib/kfmt.h"

#define FLIP_LOOK_NS 1000000ull       /* the watcher looks every 1 ms when it knows no vsync's time */
#define FLIP_AFTER_VSYNC_NS 150000ull /* and else this long after each vsync: its handler has run */
#define FLIP_OVERDUE_LOOK_NS 250000ull /* or soon, when a vsync is due and not yet counted */
#define NS_PER_KHZ_PERIOD 1000000ull  /* a pixel at 1 kHz lasts 10^6 ns */
#define BLOCKING_WAIT_NS 200000000ull /* a blocking commit waits up to 0.2 s for its vsync */
#define IN_FENCE_WAIT_NS 1000000000ull
#define MAX_OBJS 64u
#define MAX_PROPS 256u
#define EVENT_FLIP_COMPLETE 0x02u
#define DRM_MASTER_ERROR KERR_ACCES

/* The picture the controller shows, and the one to let go when it moves. */
struct picture {
    uint32_t fb; /* framebuffer id; 0 for the black frame */
    struct pvr_bo *bo;
    struct kms_commit_client *owner;
    uint32_t width, height, pitch;
};

static char watcher; /* what the watcher sleeps on */

static struct {
    struct kms_display_ports d;
    bool have_state; /* false until the first commit: the console's, as the driver says */
    struct kms_state state;
    struct kms_commit_client *master;
    uint32_t clients;
    struct picture shown;
    struct pvr_bo *black;
    /* the flip that waits for its vsync */
    bool pending;
    uint64_t since_vsync;
    struct kms_commit_client *event_to;
    uint64_t user_data;
    struct sync_fence *fence;
    struct pvr_bo *release;
    /* for /proc/kms */
    uint64_t commits, flips, events;
} kc;

/* ── the state ─────────────────────────────────────────────────────────── */

static struct kms_card driver_card(void) {
    struct kms_card card = {0};
    kc.d.snapshot(&card);
    return card;
}

/* The state, the console's until a commit made it otherwise. */
static void ensure_state(const struct kms_card *card) {
    if (!kc.have_state) {
        kms_state_console(&kc.state, card->current.hactive, card->current.vactive);
        kc.have_state = true;
    }
}

void kmscommit_card(struct kms_card *out) {
    *out = driver_card();
    if (!kc.have_state) {
        return;
    }
    out->enabled = kc.state.crtc.enable;
    out->lit = out->lit && kc.state.crtc.active;
    out->plane_fb = kc.state.plane.fb;
    if (kc.state.plane.fb != 0u && kc.state.plane.fb != KMS_ID_CONSOLE_FB) {
        out->fb_width = kc.shown.width;
        out->fb_height = kc.shown.height;
        out->fb_pitch = kc.shown.pitch;
    }
}

/* ── pictures ──────────────────────────────────────────────────────────── */

/* A frame of zeroes the size of the mode, made once. */
static struct pvr_bo *black_frame(uint32_t width, uint32_t height) {
    uint64_t bytes = (uint64_t)width * height * 4u;
    if (kc.black == NULL && pvr_bo_make("display_black", bytes, AREA_CONTIGUOUS, 0, &kc.black) == KERR_OK &&
        !kmsbuf_display_reaches(kc.black)) {
        pvr_bo_put(kc.black);
        kc.black = NULL;
    }
    return kc.black;
}

/* What state `s` shows, from the client `c` that commits it: the console's
 * picture, the client's framebuffer, or black. */
static int32_t picture_of(const struct kms_state *s, struct kms_commit_client *c, const struct kms_card *card,
                          struct picture *out) {
    const struct kms_fb *fb;
    *out = (struct picture){.width = card->current.hactive, .height = card->current.vactive,
                            .pitch = card->current.hactive * 4u};
    if (!s->crtc.active || s->plane.fb == 0u) {
        out->bo = black_frame(out->width, out->height);
        return out->bo != NULL ? KERR_OK : KERR_NOMEM;
    }
    if (s->plane.fb == KMS_ID_CONSOLE_FB) {
        out->fb = KMS_ID_CONSOLE_FB;
        return KERR_OK;
    }
    fb = c != NULL ? kmsbuf_fb(c->buffers, s->plane.fb) : NULL;
    if (fb == NULL) {
        return KERR_INVAL;
    }
    *out = (struct picture){fb->id, fb->bo, c, fb->cmd.width, fb->cmd.height, fb->cmd.pitches[0]};
    return KERR_OK;
}

/* The picture to the controller: KERR_NODEV when there is no screen (no
 * monitor, or frozen), and the commit is complete at once. */
static int show_picture(const struct picture *p) {
    phys_t at = 0;
    uint32_t stride = p->pitch;
    if (p->fb == KMS_ID_CONSOLE_FB) {
        kc.d.console(&at, &stride);
    } else if (p->bo != NULL) {
        at = kmsbuf_phys(p->bo);
    }
    return kc.d.show(at, stride);
}

/* ── completion ────────────────────────────────────────────────────────── */

static void queue_event(struct kms_commit_client *c, uint64_t sequence, uint64_t ns) {
    struct kms_event *e;
    if (c->count == KMS_EVENTS_MAX) {
        return; /* a client that never reads loses events, as Linux's does past its space */
    }
    kc.events++;
    kmstiming_event_queued();
    e = &c->events[(c->head + c->count++) % KMS_EVENTS_MAX];
    *e = (struct kms_event){EVENT_FLIP_COMPLETE, sizeof *e, kc.user_data, (uint32_t)(ns / 1000000000u),
                            (uint32_t)(ns % 1000000000u / 1000u), (uint32_t)sequence, KMS_ID_CRTC};
    chardev_wake(c->file);
    (void)sched_wake_on(c, 8u);
}

/* Counts the vsyncs a taken flip waited (1 is on time) and how long after
 * its vsync the watcher saw it. */
static void time_the_flip(uint64_t vsyncs, uint64_t last_ns) {
    kmstiming_flip_taken(vsyncs - kc.since_vsync, last_ns != 0u ? timer_ns() - last_ns : 0u);
}

/* The flip was taken: its event, its fence, the old picture let go. */
static void complete(void) {
    uint64_t vsyncs = 0, last_ns = 0;
    kc.d.vsyncs(&vsyncs, &last_ns);
    time_the_flip(vsyncs, last_ns);
    if (kc.event_to != NULL) {
        queue_event(kc.event_to, vsyncs, last_ns != 0u ? last_ns : timer_ns());
    }
    if (kc.fence != NULL) {
        sync_fence_signal(kc.fence);
        sync_fence_put(kc.fence);
        syncfile_wake_all();
    }
    if (kc.release != NULL) {
        pvr_bo_put(kc.release);
    }
    kc.event_to = NULL;
    kc.fence = NULL;
    kc.release = NULL;
    kc.pending = false;
    kc.flips++;
    (void)sched_wake_on(&kc.pending, 64u);
}

/* Taken: the controller cleared the commit and a vsync came since; or the
 * display went dark meanwhile (unplugged, frozen), when no vsync will come. */
static bool taken(void) {
    uint64_t vsyncs = 0, last_ns = 0;
    kc.d.vsyncs(&vsyncs, &last_ns);
    return (!kc.d.flip_pending() && vsyncs > kc.since_vsync) || !driver_card().lit;
}

/* When to look again for a flip: just after the next vsync, which is when the
 * controller takes one (the vsync's handler runs without the kernel lock and
 * cannot wake a thread). Polled every millisecond, a flip was seen up to a
 * frame late, and the program, which commits its next picture when it reads
 * the event, missed that vsync (E2.2). Without a vsync to go by, 1 ms. */
static uint64_t next_look(void) {
    struct kms_card card = driver_card();
    uint64_t vsyncs = 0, last_ns = 0, now = timer_ns(), period;
    const struct display_timing *t = &card.current;
    kc.d.vsyncs(&vsyncs, &last_ns);
    if (t->pixel_khz == 0u || last_ns == 0u || last_ns > now) {
        return now + FLIP_LOOK_NS;
    }
    period = (uint64_t)t->htotal * t->vtotal * NS_PER_KHZ_PERIOD / t->pixel_khz;
    if (period == 0u) {
        return now + FLIP_LOOK_NS;
    }
    if (now - last_ns >= period || vsyncs > kc.since_vsync) {
        /* a vsync is due and not yet counted; or it came, and the controller
         * has not cleared its commit bit yet: it does so a little after */
        return now + FLIP_OVERDUE_LOOK_NS;
    }
    return last_ns + ((now - last_ns) / period + 1u) * period + FLIP_AFTER_VSYNC_NS;
}

/* The watcher's sleep, and how late it woke. */
static void sleep_to(uint64_t deadline) {
    (void)sched_sleep_until(deadline);
    kmstiming_watcher_woke(timer_ns() > deadline ? timer_ns() - deadline : 0u);
}

/* The watcher: a kernel thread that sleeps until a flip waits, then looks
 * after each vsync until the controller took it. Ends never. */
static void flip_watcher(void *arg) {
    (void)arg;
    for (;;) {
        while (!kc.pending) {
            (void)sched_wait_on(&watcher, 0);
        }
        if (taken()) {
            complete();
        } else {
            sleep_to(next_look());
        }
    }
}

int kmscommit_install(const struct kms_display_ports *ports) {
    kc.d = *ports;
    return sched_start_kernel_thread("kms_flip", flip_watcher, NULL, 0);
}

/* ── applying ──────────────────────────────────────────────────────────── */

/* A waiting flip ends, up to BLOCKING_WAIT_NS; KERR_BUSY when it does not. */
static int32_t wait_for_the_flip(void) {
    uint64_t until = timer_ns() + BLOCKING_WAIT_NS;
    while (kc.pending && timer_ns() < until) {
        (void)sched_wait_on(&kc.pending, until);
    }
    return kc.pending ? KERR_BUSY : KERR_OK;
}

/* What a commit asks beyond the state: an event, a fence, waiting. */
struct commit_extras {
    struct kms_commit_client *event_to;
    uint64_t user_data;
    struct sync_fence *fence;
    bool blocking;
};

/* The new state on the screen: its picture given to the controller, held,
 * the old one let go once the controller took the new. */
/* Where in the frame a commit came (after the last vsync), and how long
 * after the last flip's end: a program that commits when it reads the flip's
 * event must do so within the frame, or the next vsync passes without one. */
static void time_the_commit(void) {
    uint64_t vsyncs = 0, last_ns = 0, now = timer_ns();
    kc.d.vsyncs(&vsyncs, &last_ns);
    kmstiming_commit(last_ns != 0u && now >= last_ns ? now - last_ns : UINT64_MAX);
}

static int32_t apply(struct kms_commit_client *c, const struct kms_state *now, const struct kms_card *card,
                     const struct commit_extras *x) {
    struct picture next;
    int32_t rc = picture_of(now, c, card, &next);
    if (rc != KERR_OK) {
        return rc;
    }
    if (next.bo != NULL && next.bo != kc.black) {
        pvr_bo_get(next.bo);
    }
    kc.release = kc.shown.bo != NULL && kc.shown.bo != kc.black ? kc.shown.bo : NULL;
    kc.shown = next;
    kc.state = *now;
    kc.commits++;
    time_the_commit();
    kc.event_to = x->event_to;
    kc.user_data = x->user_data;
    kc.fence = x->fence;
    kc.d.vsyncs(&kc.since_vsync, &(uint64_t){0});
    kc.pending = true;
    if (show_picture(&next) == KERR_NODEV) {
        complete(); /* no screen: nothing to wait for */
    }
    (void)sched_wake_on(&watcher, 1u);
    return x->blocking ? wait_for_the_flip() : KERR_OK;
}

/* ── master ────────────────────────────────────────────────────────────── */

void kmscommit_open(struct kms_commit_client *c, struct file *f, struct kms_buffers *b) {
    *c = (struct kms_commit_client){.file = f, .buffers = b};
    if (kc.master == NULL) {
        kc.master = c;
        c->was_master = true;
    }
    kc.clients++;
}

int32_t kmscommit_set_master(struct kms_commit_client *c) {
    if (kc.master == c) {
        return KERR_OK;
    }
    if (kc.master != NULL) {
        return KERR_BUSY;
    }
    if (!c->was_master && uspace_euid() != 0u) {
        return KERR_ACCES;
    }
    kc.master = c;
    c->was_master = true;
    return KERR_OK;
}

int32_t kmscommit_drop_master(struct kms_commit_client *c) {
    if (kc.master != c) {
        return KERR_INVAL;
    }
    kc.master = NULL;
    return KERR_OK;
}

/* Everybody gone: the console back on the screen, as fbdev emulation does
 * at Linux's last close. */
static void restore_the_console(void) {
    struct kms_card card = driver_card();
    struct kms_state console;
    const struct commit_extras none = {0};
    (void)wait_for_the_flip();
    kms_state_console(&console, card.current.hactive, card.current.vactive);
    (void)apply(NULL, &console, &card, &none);
}

void kmscommit_close(struct kms_commit_client *c) {
    if (kc.master == c) {
        kc.master = NULL;
    }
    if (kc.event_to == c) {
        kc.event_to = NULL;
    }
    if (kc.shown.owner == c) {
        kc.shown.owner = NULL; /* the picture stays held until something else is shown */
    }
    kmscommit_drop_blobs(c);
    if (--kc.clients == 0u && kc.have_state) {
        restore_the_console();
    }
}

void kmscommit_fb_removed(uint32_t id) {
    struct kms_card card;
    struct kms_state off;
    const struct commit_extras none = {0};
    if (!kc.have_state || kc.state.plane.fb != id || id == KMS_ID_CONSOLE_FB) {
        return;
    }
    card = driver_card();
    off = kc.state;
    off.plane.fb = 0;
    off.plane.crtc = 0;
    (void)wait_for_the_flip();
    (void)apply(NULL, &off, &card, &none);
}

/* ── commits ───────────────────────────────────────────────────────────── */

/* The lookups a commit's values need, for the committing client. */
static bool fb_size(void *ctx, uint32_t id, uint32_t *width, uint32_t *height) {
    const struct kms_commit_client *c = ctx;
    const struct kms_fb *fb = id == KMS_ID_CONSOLE_FB ? NULL : kmsbuf_fb(c->buffers, id);
    struct kms_card card;
    if (id == KMS_ID_CONSOLE_FB) {
        card = driver_card();
        *width = card.current.hactive;
        *height = card.current.vactive;
        return true;
    }
    if (fb == NULL) {
        return false;
    }
    *width = fb->cmd.width;
    *height = fb->cmd.height;
    return true;
}

static bool mode_blob(void *ctx, uint32_t id, struct kms_modeinfo *out) {
    struct kms_card card;
    uint32_t length = sizeof *out;
    (void)ctx;
    if (id == KMS_ID_BLOB_MODE) {
        card = driver_card();
        kms_modeinfo_from(&card.current, false, false, out);
        return true;
    }
    return kmscommit_blob_bytes(id, out, &length) == KERR_OK && length == sizeof *out;
}

/* drm_mode_atomic. */
struct atomic_request {
    uint32_t flags, count_objs;
    uint64_t objs_ptr, count_props_ptr, props_ptr, prop_values_ptr, reserved, user_data;
};

/* Every (object, property, value) of the request set on `now`. */
static int32_t set_all(struct kms_commit_client *c, const struct atomic_request *a, struct kms_state *now,
                       const struct kms_card *card) {
    static uint32_t objs[MAX_OBJS], counts[MAX_OBJS], props[MAX_PROPS]; /* under the kernel lock */
    static uint64_t values[MAX_PROPS];
    const struct kms_atomic_ports ports = {c, fb_size, mode_blob};
    uint32_t total = 0;
    int32_t rc = KERR_OK;
    if (a->count_objs > MAX_OBJS || uspace_copy_in(objs, a->objs_ptr, a->count_objs * 4u) != KERR_OK ||
        uspace_copy_in(counts, a->count_props_ptr, a->count_objs * 4u) != KERR_OK) {
        return a->count_objs > MAX_OBJS ? KERR_INVAL : KERR_FAULT;
    }
    for (uint32_t i = 0; i < a->count_objs; i++) {
        total += counts[i] > MAX_PROPS ? MAX_PROPS + 1u : counts[i];
    }
    if (total > MAX_PROPS) {
        return KERR_INVAL;
    }
    if (uspace_copy_in(props, a->props_ptr, total * 4u) != KERR_OK ||
        uspace_copy_in(values, a->prop_values_ptr, total * 8u) != KERR_OK) {
        return KERR_FAULT;
    }
    for (uint32_t i = 0, at = 0; i < a->count_objs && rc == KERR_OK; i++) {
        for (uint32_t j = 0; j < counts[i] && rc == KERR_OK; j++, at++) {
            rc = kms_atomic_set(now, objs[i], props[at], values[at], &card->current, &ports);
        }
    }
    return rc;
}

/* The in fence waited for (a sync file of the display's), up to a second. */
static int32_t wait_in_fence(int64_t fd) {
    int32_t why = KERR_OK;
    uint64_t until = timer_ns() + IN_FENCE_WAIT_NS;
    struct sync_fence *f = fd < 0 ? NULL : syncfile_fence_of((int32_t)fd, &why);
    if (fd < 0) {
        return KERR_OK;
    }
    if (f == NULL) {
        return why;
    }
    uint64_t from = timer_ns();
    while (!sync_fence_signalled(f) && timer_ns() < until) {
        (void)sched_sleep_until(timer_ns() + FLIP_LOOK_NS);
    }
    kmstiming_in_fence(timer_ns() - from);
    why = sync_fence_signalled(f) ? KERR_OK : KERR_BUSY;
    sync_fence_put(f);
    return why;
}

/* The out fence: a sync file for the program, its number written where the
 * commit said. */
static int32_t make_out_fence(uint64_t where, struct sync_fence **out) {
    int32_t fd;
    *out = NULL;
    if (where == 0u) {
        return KERR_OK;
    }
    *out = sync_fence_create(false);
    fd = *out == NULL ? KERR_NOMEM : syncfile_new(*out);
    if (fd < 0 || uspace_copy_out(where, &fd, sizeof fd) != KERR_OK) {
        sync_fence_put(*out);
        *out = NULL;
        return fd < 0 ? fd : KERR_FAULT;
    }
    return KERR_OK;
}

/* Who may commit, and the flags alone. */
static int32_t may_commit(const struct kms_commit_client *c, const struct atomic_request *a) {
    if (kc.master != c) {
        return DRM_MASTER_ERROR;
    }
    if (!c->atomic || a->reserved != 0u) {
        return KERR_INVAL;
    }
    return kms_atomic_flags(a->flags);
}

/* A checked state on the screen, with the commit's fences and event. */
static int32_t commit_state(struct kms_commit_client *c, struct kms_state *now, const struct kms_card *card,
                            uint32_t flags, uint64_t user_data) {
    struct commit_extras x = {.event_to = (flags & KMS_ATOMIC_PAGE_FLIP_EVENT) != 0u ? c : NULL,
                              .user_data = user_data, .blocking = (flags & KMS_ATOMIC_NONBLOCK) == 0u};
    int32_t rc = kc.pending && !x.blocking ? KERR_BUSY : wait_for_the_flip();
    rc = rc != KERR_OK ? rc : wait_in_fence(now->plane.in_fence);
    rc = rc != KERR_OK ? rc : make_out_fence(now->crtc.out_fence_ptr, &x.fence);
    now->plane.in_fence = -1; /* neither fence stays in the state */
    now->crtc.out_fence_ptr = 0;
    if (rc != KERR_OK) {
        return rc;
    }
    return apply(c, now, card, &x);
}

int32_t kmscommit_atomic(struct kms_commit_client *c, void *data) {
    const struct atomic_request *a = data;
    struct kms_card card = driver_card();
    struct kms_state now;
    const struct kms_atomic_ports ports = {c, fb_size, mode_blob};
    int32_t rc = may_commit(c, a);
    if (rc != KERR_OK) {
        return rc;
    }
    ensure_state(&card);
    now = kc.state;
    rc = set_all(c, a, &now, &card);
    rc = rc != KERR_OK ? rc : kms_atomic_check(&kc.state, &now, a->flags, &card.current, &ports);
    if (rc != KERR_OK || (a->flags & KMS_ATOMIC_TEST_ONLY) != 0u) {
        return rc;
    }
    return commit_state(c, &now, &card, a->flags, a->user_data);
}

/* drm_mode_crtc_page_flip. */
struct page_flip {
    uint32_t crtc_id, fb_id, flags, reserved;
    uint64_t user_data;
};

#define FLIP_EVENT 0x1u
#define FLIP_FLAGS 0xfu /* event, async, and the two target flags */

int32_t kmscommit_page_flip(struct kms_commit_client *c, void *data) {
    const struct page_flip *f = data;
    struct kms_card card = driver_card();
    const struct kms_atomic_ports ports = {c, fb_size, mode_blob};
    struct kms_state now;
    uint32_t w = 0, h = 0;
    int32_t rc;
    if (kc.master != c) {
        return DRM_MASTER_ERROR;
    }
    if ((f->flags & ~FLIP_FLAGS) != 0u || f->reserved != 0u || (f->flags & ~FLIP_EVENT) != 0u) {
        return KERR_INVAL; /* asynchronous and targeted flips are not offered */
    }
    if (f->crtc_id != KMS_ID_CRTC) {
        return KERR_NOENT;
    }
    if (!fb_size(c, f->fb_id, &w, &h)) {
        return KERR_NOENT;
    }
    ensure_state(&card);
    now = kc.state;
    now.plane.fb = f->fb_id;
    rc = kms_atomic_check(&kc.state, &now, f->flags & FLIP_EVENT, &card.current, &ports);
    return rc != KERR_OK ? rc : commit_state(c, &now, &card, (f->flags & FLIP_EVENT) | KMS_ATOMIC_NONBLOCK,
                                             f->user_data);
}

/* drm_mode_crtc, as SETCRTC takes it. */
struct set_crtc {
    uint64_t set_connectors_ptr;
    uint32_t count_connectors, crtc_id, fb_id, x, y, gamma_size, mode_valid;
    struct kms_modeinfo mode;
};

/* SETCRTC's connectors: each must be the one there is. */
static int32_t check_connectors(const struct set_crtc *s) {
    uint32_t ids[4];
    if (s->count_connectors > 4u) {
        return KERR_INVAL;
    }
    if (uspace_copy_in(ids, s->set_connectors_ptr, s->count_connectors * 4u) != KERR_OK) {
        return KERR_FAULT;
    }
    for (uint32_t i = 0; i < s->count_connectors; i++) {
        if (ids[i] != KMS_ID_CONNECTOR) {
            return KERR_NOENT;
        }
    }
    return s->mode_valid != 0u && s->count_connectors == 0u ? KERR_INVAL : KERR_OK;
}

/* The state SETCRTC asks for: on with its mode and framebuffer, or off. */
static int32_t setcrtc_state(struct kms_commit_client *c, const struct set_crtc *s, const struct kms_card *card,
                             struct kms_state *now) {
    uint32_t fb = s->fb_id == UINT32_MAX ? kc.state.plane.fb : s->fb_id, w = 0, h = 0;
    struct kms_modeinfo want;
    if (s->mode_valid == 0u) {
        now->crtc.enable = now->crtc.active = false;
        now->plane.fb = now->plane.crtc = now->connector_crtc = 0;
        return KERR_OK;
    }
    kms_modeinfo_from(&card->current, false, false, &want);
    if (s->mode.hdisplay != want.hdisplay || s->mode.vdisplay != want.vdisplay || s->mode.clock != want.clock) {
        return KERR_INVAL; /* the display runs one mode */
    }
    if (!fb_size(c, fb, &w, &h)) {
        return KERR_NOENT;
    }
    kms_state_console(now, card->current.hactive, card->current.vactive);
    now->plane.fb = fb;
    now->plane.src_x = (uint64_t)s->x << 16;
    now->plane.src_y = (uint64_t)s->y << 16;
    return KERR_OK;
}

int32_t kmscommit_setcrtc(struct kms_commit_client *c, void *data) {
    const struct set_crtc *s = data;
    struct kms_card card = driver_card();
    const struct kms_atomic_ports ports = {c, fb_size, mode_blob};
    struct kms_state now;
    int32_t rc;
    if (kc.master != c) {
        return DRM_MASTER_ERROR;
    }
    if (s->crtc_id != KMS_ID_CRTC) {
        return KERR_NOENT;
    }
    ensure_state(&card);
    now = kc.state;
    rc = check_connectors(s);
    rc = rc != KERR_OK ? rc : setcrtc_state(c, s, &card, &now);
    rc = rc != KERR_OK ? rc : kms_atomic_check(&kc.state, &now, KMS_ATOMIC_ALLOW_MODESET, &card.current, &ports);
    return rc != KERR_OK ? rc : commit_state(c, &now, &card, KMS_ATOMIC_ALLOW_MODESET, 0);
}

/* ── events ────────────────────────────────────────────────────────────── */

bool kmscommit_readable(const struct kms_commit_client *c) {
    return c->count != 0u;
}

int32_t kmscommit_read(struct kms_commit_client *c, void *buf, uint32_t n, bool nonblock) {
    uint32_t given = 0;
    while (c->count == 0u) {
        if (nonblock) {
            return KERR_AGAIN;
        }
        if (sched_wait_on(c, 0) != KERR_OK && c->count == 0u) {
            return KERR_INTR;
        }
    }
    kmstiming_event_read();
    while (c->count != 0u && n - given >= sizeof(struct kms_event)) {
        if (uspace_copy_out((virt_t)(uintptr_t)buf + given, &c->events[c->head], sizeof(struct kms_event)) !=
            KERR_OK) {
            return given != 0u ? (int32_t)given : KERR_FAULT;
        }
        c->head = (c->head + 1u) % KMS_EVENTS_MAX;
        c->count--;
        given += sizeof(struct kms_event);
    }
    return given != 0u ? (int32_t)given : KERR_INVAL; /* no room for even one */
}

uint32_t kmscommit_status(char *out, uint32_t room) {
    const char *showing = kc.shown.fb == KMS_ID_CONSOLE_FB ? "the console"
                          : kc.shown.fb == 0u             ? "black"
                                                          : "a framebuffer";
    size_t n = kfmt_snprintf(out, room,
                             "commits: %llu\nflips: %llu\nevents: %llu\nmaster: %s\nshowing: %s %ux%u pitch %u\n",
                             (unsigned long long)kc.commits, (unsigned long long)kc.flips,
                             (unsigned long long)kc.events, kc.master != NULL ? "yes" : "no",
                             kc.have_state ? showing : "the console", kc.shown.width, kc.shown.height,
                             kc.shown.pitch);
    n = n < room ? n : room;
    return (uint32_t)n + kmstiming_status(out + n, room - (uint32_t)n);
}
