#include "frames.h"

#include <stdio.h>
#include <stdlib.h>

#include "lore.h"
#include "motes.h"
#include "painting.h"

#define PX(n) RISKYBIRDS_PX(n)

bool frames_font(struct canvas_font *font) {
    static uint8_t bytes[1 << 20];
    FILE *file = fopen("third_party/fonts/inter/Inter-Medium.ttf", "rb");
    size_t n = file != NULL ? fread(bytes, 1, sizeof bytes, file) : 0;
    if (file != NULL) {
        fclose(file);
    }
    return n > 0 && n < sizeof bytes && canvas_font_load(font, bytes, n) == 0;
}

uint32_t *frames_canvas(struct canvas *field, int32_t guard, uint32_t guard_colour) {
    int32_t rows = PAINTING_H + 2 * guard;
    uint32_t *pixels = malloc((size_t)rows * PAINTING_W * sizeof *pixels);
    if (pixels == NULL) {
        return NULL;
    }
    for (int32_t i = 0; i < rows * PAINTING_W; i++) {
        pixels[i] = guard_colour;
    }
    *field = (struct canvas){pixels + guard * PAINTING_W, PAINTING_W, PAINTING_H, PAINTING_W};
    return pixels;
}

bool frames_guard_is_whole(const uint32_t *pixels, int32_t guard, uint32_t guard_colour) {
    const uint32_t *below = pixels + (guard + PAINTING_H) * PAINTING_W;
    for (int32_t i = 0; i < guard * PAINTING_W; i++) {
        if (pixels[i] != guard_colour || below[i] != guard_colour) {
            return false;
        }
    }
    return true;
}

/* A path for the leader that rolls a little, so that the flock is not a ruler's line. */
static void lay_a_path(struct riskybirds *run, int32_t height) {
    for (uint32_t ago = 0; ago < RISKYBIRDS_TRAIL; ago++) {
        int32_t roll = (int32_t)((run->ticks - ago) % 40u) - 20;
        run->trail[(run->ticks - ago) % RISKYBIRDS_TRAIL] = height + (roll < 0 ? -roll : roll) * 200;
    }
    run->y = run->trail[run->ticks % RISKYBIRDS_TRAIL];
    run->climb = run->y - run->trail[(run->ticks - 1u) % RISKYBIRDS_TRAIL];
}

void frames_busy(uint32_t stage, uint32_t into, struct riskybirds *run, struct scene *scene) {
    riskybirds_new(run, 7);
    scene_new_in_stage(scene, 7, stage);
    run->ticks = lore_stage_start(stage) + into;
    run->followers = 5;
    run->score = 12345u * (stage + 1u);
    lay_a_path(run, stage % 2u == 0 ? PX(212) : PX(150));
    run->skimming = run->y >= RISKYBIRDS_SKIM;
    run->thing[0] = (struct riskybirds_thing){.kind = RISKYBIRDS_WAVE, .x = PX(300), .width = PX(100), .height = PX(60 + 22 * (int32_t)stage)};
    run->thing[1] = (struct riskybirds_thing){.kind = RISKYBIRDS_WAVE, .x = PX(520), .width = PX(70), .height = PX(34)};
    run->thing[2] = (struct riskybirds_thing){.kind = RISKYBIRDS_REED, .x = PX(450), .width = PX(6), .height = PX(80 + 15 * (int32_t)stage)};
    run->thing[3] = (struct riskybirds_thing){.kind = RISKYBIRDS_GUST, .x = PX(330), .y = PX(30), .width = PX(260), .height = PX(70),
                                              .push = stage % 2u == 0 ? 50 : -50};
    run->thing[4] = (struct riskybirds_thing){.kind = RISKYBIRDS_STRAY, .x = PX(390), .y = PX(196)};
    scene->clock = 500u + into;
    scene->scroll = (int64_t)PX(9000) * (stage + 1u);
    scene->shown_score = run->score;
    for (uint32_t bird = 0; bird < SCENE_BIRDS; bird++) {
        scene->phase[bird] = bird * 37u + into * 22u;
    }
}

void frames_fullest(uint32_t stage, struct riskybirds *run, struct scene *scene) {
    frames_busy(stage, 100, run, scene);
    run->followers = RISKYBIRDS_FLOCK_MOST;
    for (uint32_t i = 5; i < RISKYBIRDS_THINGS; i++) {
        run->thing[i] = (struct riskybirds_thing){.kind = i % 3u == 0 ? RISKYBIRDS_GUST : RISKYBIRDS_WAVE, .x = PX(40 * (int32_t)i),
                                                  .y = PX(60), .width = PX(120), .height = PX(170), .push = 40};
    }
    for (uint32_t i = 0; i < MOTES_MOST; i++) {
        (void)motes_add(&scene->motes, (struct mote){.kind = 1u + i % 3u, .x = PX(10 * (int32_t)i), .y = PX(100 + (int32_t)i), .life = 30});
    }
    for (uint32_t i = 0; i < SCENE_BIRDS; i++) {
        scene->faller[i] = (struct scene_faller){.falling = true, .x = PX(60 * (int32_t)i), .y = PX(120), .turn = i};
    }
    scene->dip = SCENE_DIP_STEPS;
    scene->joining = SCENE_JOIN_STEPS / 2u;
}

void frames_ended(uint32_t stage, uint32_t settled, struct riskybirds *run, struct scene *scene) {
    frames_busy(stage, 900, run, scene);
    run->over = true;
    scene->settled = settled;
    scene->faller[0] = (struct scene_faller){.falling = settled < 20u, .leader = true, .x = RISKYBIRDS_LEADER_X, .y = PX(240), .turn = settled};
}
