/* motion_camera: the reader on a camera made in code (pictures from
 * stage.h, never a real one): no camera, a camera in use, one with no size
 * the kit reads, pictures that come and become moves, a camera pulled out
 * and plugged in again, one that falls silent; and that a look never waits
 * and a stop is prompt. */
#define _GNU_SOURCE
#include "motion_camera.h"

#include <errno.h>
#include <stdatomic.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "stage.h"

#define MJPEG 1u
#define PICTURE_BYTES (MOTION_PIXELS * 2)
#define ENTER_AT 70      /* the picture at which the player walks in: the room has been watched by then */
#define PICTURE_REAL_US 1500 /* a picture comes every millisecond and a half: fifty seconds of play pass in two */

/* A camera in code. The flags are the test's to set while the reader's thread uses it. */
static struct {
    atomic_int unplugged, in_use, jpeg_only, silent;
    atomic_int lean; /* samples the player stands to the camera's right of the middle */
    atomic_int opened, closed, given;
    struct stage stage; /* the reader's thread's only */
    int since_begin;
} fake;

static int fake_open(void *self) {
    (void)self;
    if (atomic_load(&fake.unplugged) != 0) {
        return -ENODEV;
    }
    if (atomic_load(&fake.in_use) != 0) {
        return -EBUSY;
    }
    atomic_fetch_add(&fake.opened, 1);
    return 0;
}

static int fake_modes(void *self, struct motion_luma_mode *offered, uint32_t room) {
    (void)self;
    CHECK(room >= 2u);
    offered[0] = (struct motion_luma_mode){MJPEG, 1280, 720, 30};
    offered[1] = (struct motion_luma_mode){MOTION_LUMA_YUYV, MOTION_W, MOTION_H, 30};
    return atomic_load(&fake.jpeg_only) != 0 ? 1 : 2;
}

static long fake_begin(void *self, const struct motion_luma_mode *mode) {
    (void)self;
    CHECK(mode->format == MOTION_LUMA_YUYV && mode->width == MOTION_W);
    stage_begin(&fake.stage, 5);
    fake.since_begin = 0;
    return PICTURE_BYTES;
}

static long fake_picture(void *self, uint8_t *room, size_t bytes, int wait_ms) {
    static uint8_t luma[MOTION_PIXELS];
    (void)self;
    CHECK(bytes >= PICTURE_BYTES && wait_ms == MOTION_CAMERA_WAIT_MS);
    if (atomic_load(&fake.unplugged) != 0) {
        return -1;
    }
    if (atomic_load(&fake.silent) != 0) {
        usleep((useconds_t)wait_ms * 1000u);
        return 0;
    }
    usleep(PICTURE_REAL_US);
    if (++fake.since_begin == ENTER_AT) {
        stage_enter(&fake.stage);
    }
    fake.stage.x = MOTION_W / 2 + atomic_load(&fake.lean) + fake.since_begin / 8 % 2;
    stage_picture(&fake.stage, luma);
    for (uint32_t i = 0; i < MOTION_PIXELS; i++) {
        room[2u * i] = luma[i];
        room[2u * i + 1u] = 128;
    }
    atomic_fetch_add(&fake.given, 1);
    return PICTURE_BYTES;
}

static void fake_close(void *self) {
    (void)self;
    atomic_fetch_add(&fake.closed, 1);
}

static int64_t fake_now_ms(void *self) {
    (void)self;
    return (int64_t)atomic_load(&fake.given) * 33;
}

static const struct motion_camera_device device = {
    .open = fake_open, .modes = fake_modes, .begin = fake_begin, .picture = fake_picture, .close = fake_close, .now_ms = fake_now_ms,
};

static double seconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static struct motion_camera *begin(void) {
    memset(&fake, 0, sizeof fake);
    return motion_camera_start(&device);
}

static uint32_t outline_count(const struct motion_camera_view *view) {
    uint32_t count = 0;
    for (int32_t i = 0; i < MOTION_PIXELS; i++) {
        count += motion_outline_at(view->outline, i % MOTION_W, i / MOTION_W) ? 1u : 0u;
    }
    return count;
}

enum awaited { STATE_NONE, STATE_BUSY, STATE_UNFIT, STATE_ON, READY, LEANING_LEFT, A_SECOND_OF_FIGURES };

static bool has_come(const struct motion_camera_view *view, enum awaited what) {
    switch (what) {
    case STATE_NONE:
        return view->state == MOTION_CAMERA_NONE;
    case STATE_BUSY:
        return view->state == MOTION_CAMERA_BUSY;
    case STATE_UNFIT:
        return view->state == MOTION_CAMERA_UNFIT;
    case STATE_ON:
        return view->state == MOTION_CAMERA_ON;
    case READY:
        return view->moves.ready;
    case LEANING_LEFT:
        return view->moves.lean < -0.5f;
    default:
        return view->pictures_a_second != 0;
    }
}

/* Looks until `what` has come, for ten seconds at the most; whether it came. */
static bool wait_for(struct motion_camera *camera, struct motion_camera_view *view, enum awaited what) {
    double until = seconds() + 10.0;
    do {
        motion_camera_look(camera, view);
        if (has_come(view, what)) {
            return true;
        }
        usleep(2000);
    } while (seconds() < until);
    return false;
}

static void test_no_reader_is_the_camera_off(void) {
    struct motion_camera_device half = device;
    struct motion_camera_view view;
    memset(&view, 0xff, sizeof view);
    motion_camera_look(NULL, &view);
    CHECK(view.state == MOTION_CAMERA_OFF && !view.moves.present && view.pictures == 0 && outline_count(&view) == 0);
    motion_camera_look(NULL, NULL);
    motion_camera_stop(NULL);
    half.picture = NULL;
    CHECK(motion_camera_start(NULL) == NULL && motion_camera_start(&half) == NULL);
}

static void test_every_state_but_on_has_words(void) {
    CHECK(strcmp(motion_camera_words(MOTION_CAMERA_ON), "") == 0);
    CHECK(strstr(motion_camera_words(MOTION_CAMERA_NONE), "No camera") != NULL);
    CHECK(strstr(motion_camera_words(MOTION_CAMERA_BUSY), "Another program") != NULL);
    CHECK(motion_camera_words(MOTION_CAMERA_OFF)[0] != '\0' && motion_camera_words(MOTION_CAMERA_UNFIT)[0] != '\0');
    CHECK(strcmp(motion_camera_words((enum motion_camera_state)99), "") == 0);
}

static void test_no_camera_is_said_and_one_plugged_in_later_is_found(void) {
    struct motion_camera_view view;
    struct motion_camera *camera;
    memset(&fake, 0, sizeof fake);
    atomic_store(&fake.unplugged, 1);
    camera = motion_camera_start(&device);
    CHECK(camera != NULL);
    usleep(50000);
    motion_camera_look(camera, &view);
    CHECK(view.state == MOTION_CAMERA_NONE && view.pictures == 0 && atomic_load(&fake.opened) == 0);
    atomic_store(&fake.unplugged, 0);
    CHECK(wait_for(camera, &view, STATE_ON));
    motion_camera_stop(camera);
    CHECK(atomic_load(&fake.opened) == 1 && atomic_load(&fake.closed) == 1);
}

static void test_a_camera_in_use_is_said_and_taken_when_it_is_free(void) {
    struct motion_camera_view view;
    struct motion_camera *camera;
    memset(&fake, 0, sizeof fake);
    atomic_store(&fake.in_use, 1);
    camera = motion_camera_start(&device);
    CHECK(wait_for(camera, &view, STATE_BUSY) && view.pictures == 0);
    atomic_store(&fake.in_use, 0);
    CHECK(wait_for(camera, &view, STATE_ON));
    motion_camera_stop(camera);
}

static void test_a_camera_with_no_plain_picture_is_unfit_and_closed(void) {
    struct motion_camera_view view;
    struct motion_camera *camera;
    memset(&fake, 0, sizeof fake);
    atomic_store(&fake.jpeg_only, 1);
    camera = motion_camera_start(&device);
    CHECK(wait_for(camera, &view, STATE_UNFIT));
    CHECK(atomic_load(&fake.opened) >= 1 && atomic_load(&fake.closed) == atomic_load(&fake.opened) && atomic_load(&fake.given) == 0);
    motion_camera_stop(camera);
}

static void test_pictures_become_moves_and_an_outline(void) {
    struct motion_camera_view view;
    struct motion_camera *camera = begin();
    CHECK(wait_for(camera, &view, READY));
    CHECK(view.state == MOTION_CAMERA_ON && view.moves.present && view.moves.room_known && view.moves.lean == 0.0f);
    CHECK(view.pictures > ENTER_AT && outline_count(&view) > 1500u);
    atomic_store(&fake.lean, 12);
    CHECK(wait_for(camera, &view, LEANING_LEFT)); /* to the camera's right is the player's own left */
    CHECK(wait_for(camera, &view, A_SECOND_OF_FIGURES));
    CHECK(view.pictures_a_second > 100u && view.pictures_a_second < 1000u && view.cost_us < 100000u);
    motion_camera_stop(camera);
}

static void test_a_camera_pulled_out_is_said_and_found_again(void) {
    struct motion_camera_view view;
    struct motion_camera *camera = begin();
    uint32_t before;
    CHECK(wait_for(camera, &view, READY));
    before = view.pictures;
    atomic_store(&fake.unplugged, 1);
    CHECK(wait_for(camera, &view, STATE_NONE));
    CHECK(!view.moves.present && !view.moves.ready && outline_count(&view) == 0 && view.pictures_a_second == 0);
    CHECK(view.pictures >= before); /* the count of pictures goes on */
    atomic_store(&fake.unplugged, 0);
    CHECK(wait_for(camera, &view, STATE_ON) && wait_for(camera, &view, READY)); /* the room is watched anew */
    CHECK(atomic_load(&fake.opened) == 2);
    motion_camera_stop(camera);
    CHECK(atomic_load(&fake.closed) == 2);
}

static void test_a_look_never_waits_and_a_silent_camera_is_let_go(void) {
    struct motion_camera_view view;
    struct motion_camera *camera = begin();
    double longest = 0.0, began;
    CHECK(wait_for(camera, &view, STATE_ON));
    atomic_store(&fake.silent, 1); /* every wait for a picture now lasts its whole MOTION_CAMERA_WAIT_MS */
    for (int i = 0; i < 300; i++) {
        double before = seconds();
        motion_camera_look(camera, &view);
        longest = seconds() - before > longest ? seconds() - before : longest;
        usleep(1000);
    }
    CHECK(longest < 0.02);
    for (int i = 0; i < 500 && atomic_load(&fake.opened) < 2; i++) {
        usleep(10000); /* silent for MOTION_CAMERA_SILENT_MS: let go, and looked for again at once */
    }
    CHECK(atomic_load(&fake.opened) == 2 && atomic_load(&fake.closed) == 1);
    atomic_store(&fake.silent, 0);
    CHECK(wait_for(camera, &view, STATE_ON) && wait_for(camera, &view, READY));
    atomic_store(&fake.silent, 1);
    began = seconds();
    motion_camera_stop(camera);
    CHECK(seconds() - began < 1.0); /* a stop is seen within one wait */
}

int main(void) {
    test_no_reader_is_the_camera_off();
    test_every_state_but_on_has_words();
    test_no_camera_is_said_and_one_plugged_in_later_is_found();
    test_a_camera_in_use_is_said_and_taken_when_it_is_free();
    test_a_camera_with_no_plain_picture_is_unfit_and_closed();
    test_pictures_become_moves_and_an_outline();
    test_a_camera_pulled_out_is_said_and_found_again();
    test_a_look_never_waits_and_a_silent_camera_is_let_go();
    return failures;
}
