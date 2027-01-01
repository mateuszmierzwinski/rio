#include "frames.h"

#include <stdio.h>
#include <stdlib.h>

#include "painting.h"
#include "pilot.h"
#include "stage.h"

#define STEPS_MOST 200000u /* a climb that has not got there by then is given up */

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
    for (int32_t i = 0; pixels != NULL && i < rows * PAINTING_W; i++) {
        pixels[i] = guard_colour;
    }
    if (pixels != NULL) {
        *field = (struct canvas){pixels + guard * PAINTING_W, PAINTING_W, PAINTING_H, PAINTING_W};
    }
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

void frames_stand_on(struct leafleap *g, uint32_t leaf) {
    struct leafleap_leaf *on = &g->leaf[leaf % LEAFLEAP_LEAVES];
    if (leafleap_leaf_numbered(g, leaf) == NULL) {
        return;
    }
    on->fell = 0; /* a dry leaf that dropped is whole again: Kip is to stand */
    on->stood = 0;
    g->over = false;
    g->over_steps = 0;
    g->x = on->x;
    g->h = on->h;
    g->vx = g->vh = 0;
    g->standing = (int32_t)leaf;
    g->leapt = false;
    g->foot = on->h - LEAFLEAP_HEIGHT * 2 / 5;
}

void frames_climb_to(struct leafleap *g, uint64_t seed, uint32_t leaf) {
    struct pilot pilot = {0};
    leafleap_new(g, seed);
    for (uint32_t step = 0; step < STEPS_MOST && (g->standing < (int32_t)leaf || g->over); step++) {
        struct leafleap_input in = pilot_choose(&pilot, g);
        if (g->over) {
            frames_stand_on(g, g->reached);
        }
        leafleap_step(g, &in);
    }
    frames_stand_on(g, (uint32_t)(g->standing > 0 ? g->standing : 0));
}

void frames_player(struct motion *kit, bool leaning) {
    static uint8_t picture[MOTION_PIXELS];
    struct stage stage;
    motion_begin(kit);
    stage_begin(&stage, 4);
    for (uint32_t i = 0; i < 240u; i++) {
        if (i == 60u) {
            stage_enter(&stage);
        }
        if (stage.player) {
            stage.x = MOTION_W / 2 + (int32_t)(i / 8u % 2u) + (leaning && i > 228u ? (int32_t)(i - 228u) * 3 : 0); /* stepping aside as the last picture is taken */
        }
        stage_picture(&stage, picture);
        (void)motion_frame(kit, picture, sizeof picture, (int64_t)i * 33);
    }
}
