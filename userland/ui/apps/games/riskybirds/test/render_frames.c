/* render_frames: host only, for the eye: one frame of each stage, of each
 * opening scene, of a stage's line, of a loss and of a flight's end, as PNG
 * files in the directory given; and what a frame costs here, now and as the
 * game drew before it had a world.
 *
 *   bazel run //userland/ui/apps/games/riskybirds:render_frames -- <directory> */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "before.h"
#include "brush.h"
#include "cards.h"
#include "frames.h"
#include "lore.h"
#include "opening.h"
#include "painting.h"
#include "png.h"

#define ROUNDS 200

static struct canvas field;
static struct canvas_font font;
static const char *directory;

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

static void stages(void) {
    static struct riskybirds run;
    static struct scene scene;
    for (uint32_t stage = 0; stage < LORE_STAGES; stage++) {
        frames_busy(stage, 600, &run, &scene);
        painting_field(&field, &run, &scene);
        save("stage", stage);
        frames_busy(stage, 110, &run, &scene);
        painting_field(&field, &run, &scene);
        cards_stage_line(&field, &font, run.ticks);
        save("stage-turning", stage);
    }
}

static void scenes(void) {
    for (uint32_t scene = 0; scene < LORE_SCENES; scene++) {
        opening_paint(&field, &font, scene * LORE_SCENE_STEPS + LORE_SCENE_STEPS / 2u);
        save("opening", scene);
    }
}

static void moments(void) {
    static struct riskybirds run;
    static struct scene scene;
    struct cards_end end = {.run = &run, .scene = &scene, .best = 20000};
    riskybirds_new(&run, 3);
    scene_new(&scene, 3);
    riskybirds_pause(&run, true);
    painting_field(&field, &run, &scene);
    cards_title(&field, &font);
    cards_plate(&field, &font, "Space to fly. Up and Down steer.");
    save("moment-start", 0);
    frames_fullest(LORE_MOON_ROAD, &run, &scene);
    painting_field(&field, &run, &scene);
    save("moment-fullest", 0);
    frames_ended(LORE_OPEN_WATER, 10, &run, &scene);
    painting_field(&field, &run, &scene);
    save("moment-lost", 0);
    frames_ended(LORE_MORNING_SHORE, 120, &run, &scene);
    painting_field(&field, &run, &scene);
    cards_flight_end(&field, &font, &end);
    save("moment-end", 0);
}

/* Whether anything that can be hit stands in the 260 pixels ahead of the leader. */
static bool something_ahead(const struct riskybirds *run) {
    for (uint32_t i = 0; i < RISKYBIRDS_THINGS; i++) {
        const struct riskybirds_thing *t = &run->thing[i];
        bool hazard = t->kind == RISKYBIRDS_WAVE || t->kind == RISKYBIRDS_REED;
        if (hazard && t->x + t->width > RISKYBIRDS_LEADER_X - RISKYBIRDS_PX(230) && t->x < RISKYBIRDS_LEADER_X + RISKYBIRDS_PX(260)) {
            return true;
        }
    }
    return false;
}

/* A whole flight flown by a careful hand (low over clear water, up to the haven before anything), with pictures along it. */
static void flight(void) {
    static const uint32_t pictured[] = {90, 700, 1560, 1640, 1760, 3000, 4290, 4400, 5600, 7560, 7700, 9000, 10560, 10700, 11400};
    static struct riskybirds run;
    static struct scene scene;
    uint32_t next = 0;
    riskybirds_new(&run, 12);
    scene_new(&scene, 12);
    while (next < sizeof pictured / sizeof pictured[0] && !run.over) {
        struct riskybirds before = run;
        int32_t aim = something_ahead(&run) ? RISKYBIRDS_PX(80) : RISKYBIRDS_PX(225);
        riskybirds_step(&run, run.y > aim ? -1 : 0);
        scene_follow(&scene, &before, &run);
        if (run.ticks == pictured[next]) {
            painting_field(&field, &run, &scene);
            cards_stage_line(&field, &font, run.ticks);
            save("flight", run.ticks);
            next++;
        }
    }
    printf("the flight: %u steps, a flock of %u, %u lost, %s\n", run.ticks, 1u + run.followers, run.lost, run.over ? "over" : "flying");
}

/* Birds large, one for each eighth of the beat, level, rising and sinking: to judge the wing by. */
static void sheet(void) {
    struct canvas big = field;
    canvas_fill(&field, (struct canvas_rect){0, 0, PAINTING_W, PAINTING_H}, canvas_rgba(120, 130, 170, 255));
    for (uint32_t i = 0; i < 24u; i++) {
        struct painting_bird bird = {.x = 60.0f + (float)(i % 8u) * 76.0f, .y = 55.0f + (float)(i / 8u) * 95.0f,
                                     .plumage = {.size = 3.0f}, .phase = i % 8u * 32u, .tilt = ((int32_t)(i / 8u) - 1) * 80,
                                     .body = canvas_rgba(250, 244, 236, 255), .shade = canvas_rgba(170, 164, 180, 255),
                                     .wing = canvas_rgba(40, 36, 60, 255)};
        painting_a_bird(&big, &bird);
    }
    save("sheet", 0);
}

/* What the flight in `run` costs to draw on this machine, now and before: the mean of ROUNDS, in microseconds, and the drawing operations. */
static void cost_of(const char *name, const struct riskybirds *run, const struct scene *scene) {
    uint64_t operations;
    uint32_t old = 0;
    int64_t began, now_us;
    painting_field(&field, run, scene); /* the backdrop is made here, not in what is timed */
    operations = brush_operations();
    began = microseconds();
    for (int32_t round = 0; round < ROUNDS; round++) {
        painting_field(&field, run, scene);
    }
    now_us = (microseconds() - began) / ROUNDS;
    operations = (brush_operations() - operations) / ROUNDS;
    began = microseconds();
    for (int32_t round = 0; round < ROUNDS; round++) {
        old = before_paint(&field, run);
    }
    printf("%s: now %llu operations, %lld us a frame; before %u operations, %lld us a frame\n", name,
           (unsigned long long)operations, (long long)now_us, old, (long long)((microseconds() - began) / ROUNDS));
}

static void costs(void) {
    static struct riskybirds run;
    static struct scene scene;
    char name[32];
    for (uint32_t stage = 0; stage < LORE_STAGES; stage++) {
        frames_busy(stage, 600, &run, &scene);
        snprintf(name, sizeof name, "stage %u", stage);
        cost_of(name, &run, &scene);
    }
    frames_fullest(LORE_MOON_ROAD, &run, &scene);
    scene.dip = 0;
    cost_of("the fullest field", &run, &scene);
}

/* What the dearest frame costs: one in which a turning stage's backdrop is made anew (every ninth or tenth frame of a turn). */
static void cost_of_a_turn(void) {
    static struct riskybirds run;
    static struct scene scene;
    uint64_t operations = brush_operations();
    int64_t began = microseconds();
    for (int32_t round = 0; round < ROUNDS; round++) {
        frames_busy(LORE_MOON_ROAD, 20u + (uint32_t)(round % 2) * 40u, &run, &scene); /* two palettes in turn: each frame makes its own */
        painting_field(&field, &run, &scene);
    }
    printf("a frame that makes its backdrop anew: %llu operations, %lld us\n",
           (unsigned long long)((brush_operations() - operations) / ROUNDS), (long long)((microseconds() - began) / ROUNDS));
}

int main(int argc, char **argv) {
    uint32_t *pixels = frames_canvas(&field, 0, 0);
    if (argc != 2 || pixels == NULL || !frames_font(&font)) {
        fprintf(stderr, "usage: render_frames <directory>   (run from the repository's root, or with bazel run)\n");
        return 2;
    }
    directory = argv[1];
    stages();
    scenes();
    moments();
    flight();
    sheet();
    costs();
    cost_of_a_turn();
    free(pixels);
    return 0;
}
