/* bootlogo_art — the RiO OS logo, as the boot screen draws it.
 *
 * Matt's artwork (`kernel/assets/rio-os-logo.webp`, 2026-12-20), scaled once
 * per display mode on the host with a good filter, cut to 256 colours, and
 * kept as runs: `kernel/scripts/make_bootlogo_art.sh` writes
 * `bootlogo_art.c`, which is committed and never written by the build. */
#ifndef MINIKERN_CORE_BOOTLOGO_ART_H
#define MINIKERN_CORE_BOOTLOGO_ART_H

#include <stdint.h>

/* A picture as runs of one colour: two bytes each, the run's length (1 to
 * 255) and its colour's index in the palette. A run never crosses a line. */
struct bootlogo_art {
    uint32_t width;
    uint32_t height;
    const uint32_t *palette; /* 0xRRGGBB */
    uint32_t colours;
    const uint8_t *runs;
    uint32_t run_bytes;
};

/* The logo for a 1080-line display, and for a 720-line one. */
extern const struct bootlogo_art bootlogo_art_1080;
extern const struct bootlogo_art bootlogo_art_720;

/* The status lines, set in Inter Medium (kernel/scripts/make_bootlogo_words.sh
 * writes bootlogo_words.c): navy on white, for the two modes. */
extern const struct bootlogo_art bootlogo_word_starting_1080, bootlogo_word_restarting_1080,
    bootlogo_word_shutting_down_1080;
extern const struct bootlogo_art bootlogo_word_starting_720, bootlogo_word_restarting_720,
    bootlogo_word_shutting_down_720;

#endif
