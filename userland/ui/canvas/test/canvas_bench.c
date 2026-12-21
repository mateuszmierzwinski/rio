/* canvas_bench — what each of canvas's operations costs (plan E4.2; Rule
 * 18.2's benchmarks): on the screen we have (1280 x 720) and a 600 x 400
 * window, so the numbers read as a share of a 16.7 ms frame. */
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "effects.h"

#define SW 1280
#define SH 720
#define WW 600
#define WH 400

static double now(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void report(const char *what, double seconds, int runs) {
    double us = seconds * 1e6 / runs;
    printf("%-40s %9.1f us  (%5.1f%% of a 60 Hz frame)\n", what, us, us / 166.67);
}

#define TIME(what, runs, stmt)                         \
    do {                                               \
        double t0 = now();                             \
        for (int i_ = 0; i_ < (runs); i_++) {          \
            stmt;                                      \
        }                                              \
        report(what, now() - t0, runs);                \
    } while (0)

static uint32_t screen_px[SW * SH], window_px[WW * WH];
static uint32_t patch_px[CANVAS_GLASS_PATCH_MAX * CANVAS_GLASS_PATCH_MAX];

int main(void) {
    struct canvas screen = {screen_px, SW, SH, SW}, window = {window_px, WW, WH, WW}, patch = {patch_px, 0, 0, 0};
    const struct canvas_rect all = {0, 0, SW, SH}, win = {340, 160, WW, WH};
    const struct canvas_glass glass = {.patch = 64, .blur = 20, .whiten = 40, .grey = 30};
    for (int i = 0; i < SW * SH; i++) {
        screen_px[i] = 0xff000000u | (uint32_t)(i * 2654435761u >> 8);
    }
    canvas_fill(&window, (struct canvas_rect){0, 0, WW, WH}, canvas_rgba(240, 240, 255, 200));
    TIME("fill the screen", 50, canvas_fill(&screen, all, 0xff203040u));
    TIME("fill_over the screen (alpha 50%)", 20, canvas_fill_over(&screen, all, canvas_rgba(255, 255, 255, 128)));
    TIME("draw a 600x400 window (alpha 78%)", 50, canvas_draw(&screen, 340, 160, &window, (struct canvas_rect){0, 0, WW, WH}, 255));
    TIME("round rect 600x400, r 12", 50, canvas_round_rect(&screen, win, 12, canvas_rgba(255, 255, 255, 60)));
    TIME("shadow 600x400, blur 16", 5, canvas_shadow(&screen, win, 12, 16, canvas_rgba(0, 0, 0, 90)));
    TIME("glass patch for a 600x400 window", 200, canvas_glass_patch(&screen, win, &glass, &patch));
    TIME("scale the patch to 600x400", 20, canvas_scale(&screen, win, &patch, (struct canvas_rect){0, 0, patch.width, patch.height}));
    TIME("frost 600x400", 20, canvas_frost(&screen, win, 40, 30));
    TIME("blur the screen, r 8, 3 passes", 2, canvas_blur(&screen, all, 8, 3));
    return 0;
}
