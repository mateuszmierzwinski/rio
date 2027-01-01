#define _GNU_SOURCE
#include "motion_camera.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PICTURE_MOST (8u << 20) /* bytes: twice the kernel's largest picture; a camera that asks for more is not used */
#define NAP_MS 20               /* the thread's sleep between looks at whether it is to stop */
#define SECOND_US 1000000

struct motion_camera {
    struct motion_camera_device device;
    pthread_t thread;
    atomic_bool stopping;
    pthread_mutex_t lock; /* protects `view`, the only thing the game's thread reads */
    struct motion_camera_view view;
    /* The reader's thread's own from here on. */
    bool open;
    struct motion_luma_mode mode;
    uint8_t *picture; /* one picture as read: overwritten by the next, cleared when the camera goes */
    size_t room;
    uint8_t luma[MOTION_PIXELS];
    struct motion motion;
    int32_t silent_ms;
    int64_t second_began_us, second_cost_us;
    uint32_t second_pictures;
};

static int64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * SECOND_US + t.tv_nsec / 1000;
}

/* The state a game sees; with any state but "on" the moves, the outline and the second's figures are cleared. */
static void say(struct motion_camera *c, enum motion_camera_state state) {
    uint32_t pictures;
    pthread_mutex_lock(&c->lock);
    pictures = c->view.pictures;
    if (state != MOTION_CAMERA_ON) {
        memset(&c->view, 0, sizeof c->view);
    }
    c->view.pictures = pictures;
    c->view.state = state;
    pthread_mutex_unlock(&c->lock);
}

/* The camera closed and everything that came from it cleared. */
static void let_go(struct motion_camera *c, enum motion_camera_state state) {
    c->device.close(c->device.self);
    c->open = false;
    if (c->picture != NULL) {
        memset(c->picture, 0, c->room);
    }
    memset(c->luma, 0, sizeof c->luma);
    motion_begin(&c->motion);
    say(c, state);
}

static enum motion_camera_state state_after(long error) {
    return error == MOTION_CAMERA_IN_USE ? MOTION_CAMERA_BUSY : MOTION_CAMERA_NONE;
}

/* Room for a picture of `bytes`, made when what is there is too small. */
static bool room_for(struct motion_camera *c, size_t bytes) {
    if (bytes > PICTURE_MOST) {
        return false;
    }
    if (c->room < bytes) {
        free(c->picture);
        c->picture = calloc(1, bytes);
        c->room = c->picture != NULL ? bytes : 0;
    }
    return c->picture != NULL;
}

/* The open camera asked what it offers, its best size settled and its
 * pictures started. False, with the camera let go and the state said, when
 * it has no size the kit can use or would not start. */
static bool settle_a_size(struct motion_camera *c) {
    struct motion_luma_mode offered[MOTION_CAMERA_MODES];
    int count = c->device.modes(c->device.self, offered, MOTION_CAMERA_MODES);
    long most;
    if (count < 0) {
        let_go(c, state_after(count));
        return false;
    }
    if (!motion_luma_choose(offered, (uint32_t)count < MOTION_CAMERA_MODES ? (uint32_t)count : MOTION_CAMERA_MODES, &c->mode)) {
        let_go(c, MOTION_CAMERA_UNFIT);
        return false;
    }
    most = c->device.begin(c->device.self, &c->mode);
    if (most < (long)motion_luma_bytes(&c->mode) || !room_for(c, (size_t)most)) {
        let_go(c, state_after(most));
        return false;
    }
    return true;
}

/* The camera looked for: opened, settled, and the kit begun anew for it. False, with the state said, when there is none to use. */
static bool find_the_camera(struct motion_camera *c) {
    int opened = c->device.open(c->device.self);
    if (opened < 0) {
        say(c, state_after(opened));
        return false;
    }
    c->open = true;
    if (!settle_a_size(c)) {
        return false;
    }
    motion_begin(&c->motion);
    c->silent_ms = 0;
    c->second_began_us = now_us();
    c->second_pictures = 0;
    c->second_cost_us = 0;
    say(c, MOTION_CAMERA_ON);
    return true;
}

/* The second's figures, when a second is full: pictures a second, and what one cost. Called with the lock held. */
static void count_the_second(struct motion_camera *c, int64_t cost_us) {
    int64_t now = now_us(), elapsed = now - c->second_began_us;
    c->second_pictures++;
    c->second_cost_us += cost_us;
    if (elapsed < SECOND_US) {
        return;
    }
    c->view.pictures_a_second = (uint32_t)((int64_t)c->second_pictures * SECOND_US / elapsed);
    c->view.cost_us = (uint32_t)(c->second_cost_us / c->second_pictures);
    c->second_began_us = now;
    c->second_pictures = 0;
    c->second_cost_us = 0;
}

/* What the kit made of the last picture, put where the game looks. */
static void publish(struct motion_camera *c, int64_t cost_us) {
    pthread_mutex_lock(&c->lock);
    c->view.moves = c->motion.moves;
    memcpy(c->view.outline, c->motion.outline, sizeof c->view.outline);
    for (int32_t cell = 0; cell < MOTION_CELLS; cell++) {
        c->view.vectors[cell] = motion_vector_at(&c->motion, cell % MOTION_CELLS_ACROSS, cell / MOTION_CELLS_ACROSS);
    }
    c->view.pictures++;
    count_the_second(c, cost_us);
    pthread_mutex_unlock(&c->lock);
}

/* One wait for a picture: reduced, judged and published when one came. A
 * camera that is gone, or silent for MOTION_CAMERA_SILENT_MS, is let go. */
static void take_a_picture(struct motion_camera *c) {
    long got = c->device.picture(c->device.self, c->picture, c->room, MOTION_CAMERA_WAIT_MS);
    int64_t began = now_us();
    c->silent_ms = got == 0 ? c->silent_ms + MOTION_CAMERA_WAIT_MS : 0;
    if (got < 0 || c->silent_ms >= MOTION_CAMERA_SILENT_MS) {
        let_go(c, MOTION_CAMERA_NONE);
        return;
    }
    if (got > 0 && motion_luma_reduce(c->picture, (size_t)got, &c->mode, c->luma) &&
        motion_frame(&c->motion, c->luma, sizeof c->luma, c->device.now_ms(c->device.self))) {
        publish(c, now_us() - began);
    }
}

/* Sleeps `ms`, in pieces short enough to see a stop soon. */
static void nap(const struct motion_camera *c, int32_t ms) {
    const struct timespec piece = {.tv_sec = 0, .tv_nsec = NAP_MS * 1000000L};
    for (int32_t slept = 0; slept < ms && !atomic_load(&c->stopping); slept += NAP_MS) {
        nanosleep(&piece, NULL);
    }
}

/* The reader's thread: looks for the camera while there is none, reads it
 * while there is one, until motion_camera_stop says to stop; then lets the
 * camera go. motion_camera_stop joins it. */
static void *watch(void *arg) {
    struct motion_camera *c = arg;
    while (!atomic_load(&c->stopping)) {
        if (c->open) {
            take_a_picture(c);
        } else if (!find_the_camera(c)) {
            nap(c, MOTION_CAMERA_RETRY_MS);
        }
    }
    if (c->open) {
        let_go(c, MOTION_CAMERA_NONE);
    }
    return NULL;
}

static bool is_whole(const struct motion_camera_device *d) {
    return d != NULL && d->open != NULL && d->modes != NULL && d->begin != NULL && d->picture != NULL && d->close != NULL &&
           d->now_ms != NULL;
}

struct motion_camera *motion_camera_start(const struct motion_camera_device *device) {
    struct motion_camera *c = is_whole(device) ? calloc(1, sizeof *c) : NULL;
    if (c == NULL) {
        return NULL;
    }
    c->device = *device;
    c->view.state = MOTION_CAMERA_NONE;
    atomic_init(&c->stopping, false);
    if (pthread_mutex_init(&c->lock, NULL) != 0) {
        free(c);
        return NULL;
    }
    if (pthread_create(&c->thread, NULL, watch, c) != 0) {
        pthread_mutex_destroy(&c->lock);
        free(c);
        return NULL;
    }
    return c;
}

void motion_camera_look(struct motion_camera *camera, struct motion_camera_view *view) {
    if (view == NULL) {
        return;
    }
    if (camera == NULL) {
        memset(view, 0, sizeof *view);
        view->state = MOTION_CAMERA_OFF;
        return;
    }
    pthread_mutex_lock(&camera->lock);
    *view = camera->view;
    pthread_mutex_unlock(&camera->lock);
}

void motion_camera_stop(struct motion_camera *camera) {
    if (camera == NULL) {
        return;
    }
    atomic_store(&camera->stopping, true);
    pthread_join(camera->thread, NULL);
    pthread_mutex_destroy(&camera->lock);
    free(camera->picture);
    memset(camera, 0, sizeof *camera);
    free(camera);
}

const char *motion_camera_words(enum motion_camera_state state) {
    switch (state) {
    case MOTION_CAMERA_OFF:
        return "The camera is off.";
    case MOTION_CAMERA_NONE:
        return "No camera is plugged in.";
    case MOTION_CAMERA_BUSY:
        return "Another program is using the camera.";
    case MOTION_CAMERA_UNFIT:
        return "This camera has no picture the game can read.";
    default:
        return "";
    }
}
