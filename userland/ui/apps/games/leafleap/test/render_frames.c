/* render_frames: host only, for the eye: frames of Leafleap as PNG files in
 * the directory given, with no window and no camera: the start and what it
 * says while the kit gets to know the room and the player, a climb in each
 * stage of the sky, every kind of leaf, Kip's poses, a pause, a climb's
 * end; and what a frame costs to draw here. The player's outline in the
 * corner is of a player made in code (the motion kit's stage).
 *
 *   bazel run //userland/ui/apps/games/leafleap:render_frames -- <directory> */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "cards.h"
#include "frames.h"
#include "motion_camera.h"
#include "painting.h"
#include "png.h"
#include "steer.h"
#include "weather.h"

#define ROUNDS 200

static struct canvas field;
static struct canvas_font font;
static const char *directory;
static struct leafleap climb;
static struct motion kit;

static void save(const char *name, uint32_t number) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s-%u.png", directory, name, number);
    if (png_save(&field, path) != 0) {
        fprintf(stderr, "render_frames: %s was not written\n", path);
        exit(1);
    }
    printf("%s\n", path);
}

static int64_t microseconds(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

/* A frame as the game draws one: the field, the panel for what the camera's reader says, the cards. */
static void frame(const struct motion_camera_view *view, struct steer_reading reading, uint32_t best) {
    const struct painting_panel panel = {.outline = view->state == MOTION_CAMERA_ON ? view->outline : NULL,
                                         .vectors = view->state == MOTION_CAMERA_ON ? view->vectors : NULL, .reading = reading,
                                         .steering = view->moves.ready};
    char words[STEER_WORDS];
    steer_words(view, words);
    painting_field(&field, &climb);
    painting_panel(&field, &panel);
    if (climb.reached == 0 && climb.standing == 0) {
        cards_title(&field, &font);
    }
    cards_height(&field, &font, climb.reached);
    cards_plate(&field, &font, CARDS_TOP, words);
    if (climb.paused) {
        cards_plate(&field, &font, CARDS_MIDDLE, "Paused. P or Space goes on.");
    }
    cards_end(&field, &font, &climb, best);
}

/* What the reader would give for the kit as it is. */
static struct motion_camera_view view_of_the_kit(void) {
    struct motion_camera_view view = {.state = MOTION_CAMERA_ON, .moves = kit.moves};
    memcpy(view.outline, kit.outline, sizeof view.outline);
    for (int32_t cell = 0; cell < MOTION_CELLS; cell++) {
        view.vectors[cell] = motion_vector_at(&kit, cell % MOTION_CELLS_ACROSS, cell / MOTION_CELLS_ACROSS);
    }
    return view;
}

/* The start, as the kit gets to know the room and then the player; and with no camera. */
static void starts(void) {
    struct motion_camera_view view = {.state = MOTION_CAMERA_ON};
    const struct steer_reading nothing = {0};
    leafleap_new(&climb, 5);
    frame(&view, nothing, 0);
    save("start-room", 0);
    view.moves.room_known = true;
    frame(&view, nothing, 0);
    save("start-stand", 0);
    frames_player(&kit, false);
    view = view_of_the_kit();
    view.moves.ready = false;
    frame(&view, nothing, 0);
    save("start-still", 0);
    view = view_of_the_kit();
    frame(&view, nothing, 0);
    save("start-ready", 0);
    for (uint32_t state = MOTION_CAMERA_OFF; state <= MOTION_CAMERA_UNFIT; state++) {
        view = (struct motion_camera_view){.state = (enum motion_camera_state)state};
        frame(&view, nothing, 0);
        save("start-nocamera", state);
    }
}

/* A climb in each stage of the sky, the player leaning left. */
static void stages(void) {
    static const uint32_t leaf[WEATHER_STAGES] = {6, 24, 52, 84, 124, 170};
    struct motion_camera_view view;
    frames_player(&kit, true);
    view = view_of_the_kit();
    for (uint32_t stage = 0; stage < WEATHER_STAGES; stage++) {
        frames_climb_to(&climb, 20u + stage, leaf[stage]);
        frame(&view, (struct steer_reading){.left = true}, 60);
        save("stage", stage);
    }
}

/* Every kind of leaf in one view, with Kip in each of its poses in turn. */
static void kinds_and_poses(void) {
    static const char *const pose[] = {"standing", "crouching", "rising", "falling"};
    struct motion_camera_view view = {.state = MOTION_CAMERA_OFF};
    frames_climb_to(&climb, 31, 40);
    for (uint32_t i = 0; i < 4u; i++) {
        struct leafleap_leaf *leaf = &climb.leaf[(40u + i) % LEAFLEAP_LEAVES];
        leaf->kind = (enum leafleap_kind)i;
        leaf->stood = i == LEAFLEAP_DRY ? 24 : 0;
    }
    for (uint32_t i = 0; i < 4u; i++) {
        frames_stand_on(&climb, 40);
        climb.crouch = i == 1u;
        climb.standing = i >= 2u ? -1 : climb.standing;
        climb.h += i >= 2u ? LEAFLEAP_PX(60) : 0;
        climb.vh = i == 2u ? LEAFLEAP_PX(10) : (i == 3u ? -LEAFLEAP_PX(10) : 0);
        frame(&view, (struct steer_reading){.jump = i == 2u, .crouch = i == 1u}, 60);
        save(pose[i], 0);
    }
}

/* A pause, and a climb's end: Kip coming down, the card of a climb under the best, and of a new best. */
static void moments(void) {
    struct motion_camera_view view;
    frames_player(&kit, false);
    view = view_of_the_kit();
    frames_climb_to(&climb, 12, 33);
    leafleap_pause(&climb, true);
    frame(&view, (struct steer_reading){0}, 60);
    save("moment-paused", 0);
    leafleap_pause(&climb, false);
    climb.over = true;
    climb.over_steps = 12;
    frame(&view, (struct steer_reading){0}, 60);
    save("moment-floating", 0);
    climb.over_steps = 90;
    frame(&view, (struct steer_reading){0}, 60);
    save("moment-end", 0);
    frame(&view, (struct steer_reading){.jump = true}, 20);
    save("moment-end-best", 0);
}

/* What a frame costs to draw on this machine in each stage: the mean of ROUNDS, in microseconds, the panel and the cards with it. */
static void costs(void) {
    static const uint32_t leaf[WEATHER_STAGES] = {6, 24, 52, 84, 124, 170};
    struct motion_camera_view view;
    frames_player(&kit, true);
    view = view_of_the_kit();
    for (uint32_t stage = 0; stage < WEATHER_STAGES; stage++) {
        int64_t began;
        frames_climb_to(&climb, 20u + stage, leaf[stage]);
        began = microseconds();
        for (int32_t round = 0; round < ROUNDS; round++) {
            frame(&view, (struct steer_reading){.left = true}, 60);
        }
        printf("%s: %lld us a frame\n", weather_stage_name(stage), (long long)((microseconds() - began) / ROUNDS));
    }
}

int main(int argc, char **argv) {
    uint32_t *pixels = frames_canvas(&field, 0, 0);
    if (argc != 2 || pixels == NULL || !frames_font(&font)) {
        fprintf(stderr, "usage: render_frames <directory>   (run from the repository's root, or with bazel run)\n");
        return 2;
    }
    directory = argv[1];
    starts();
    stages();
    kinds_and_poses();
    moments();
    costs();
    free(pixels);
    return 0;
}
