#include "motion_luma.h"

#define SPARSE_FROM 4u /* of a block this many rows high or more every second row is read: half the work */

bool motion_luma_fits(const struct motion_luma_mode *mode) {
    return mode != NULL && mode->format == MOTION_LUMA_YUYV && mode->width != 0 && mode->height != 0 &&
           mode->width <= MOTION_LUMA_SIDE_MOST && mode->height <= MOTION_LUMA_SIDE_MOST && mode->width % MOTION_W == 0 &&
           mode->height % MOTION_H == 0;
}

/* Whether size `a` is the better one to ask for than `b`: fast enough when
 * `b` is not; of two that are fast enough the smaller; of two that are not
 * the faster. */
static bool is_better(const struct motion_luma_mode *a, const struct motion_luma_mode *b) {
    bool a_fast = a->fps >= MOTION_LUMA_FPS_LEAST, b_fast = b->fps >= MOTION_LUMA_FPS_LEAST;
    if (a_fast != b_fast) {
        return a_fast;
    }
    return a_fast ? a->width * a->height < b->width * b->height : a->fps > b->fps;
}

bool motion_luma_choose(const struct motion_luma_mode *offered, uint32_t count, struct motion_luma_mode *chosen) {
    const struct motion_luma_mode *best = NULL;
    for (uint32_t i = 0; offered != NULL && chosen != NULL && i < count; i++) {
        if (motion_luma_fits(&offered[i]) && (best == NULL || is_better(&offered[i], best))) {
            best = &offered[i];
        }
    }
    if (best != NULL) {
        *chosen = *best;
    }
    return best != NULL;
}

size_t motion_luma_bytes(const struct motion_luma_mode *mode) {
    return motion_luma_fits(mode) ? (size_t)mode->width * mode->height * 2u : 0;
}

/* The mean luma of a block `across` samples by `down` rows whose first byte
 * is `block`, in a picture of `row_bytes` bytes a row: of every row of a low
 * block, and of every second row of one SPARSE_FROM rows high or more. */
static uint8_t block_mean(const uint8_t *block, uint32_t across, uint32_t down, size_t row_bytes) {
    uint32_t sum = 0, rows = 0, step = down >= SPARSE_FROM ? 2u : 1u;
    for (uint32_t y = 0; y < down; y += step) {
        const uint8_t *row = block + y * row_bytes;
        for (uint32_t x = 0; x < across; x++) {
            sum += row[2u * x];
        }
        rows++;
    }
    return (uint8_t)(sum / (across * rows));
}

bool motion_luma_reduce(const uint8_t *yuyv, size_t bytes, const struct motion_luma_mode *mode, uint8_t luma[MOTION_PIXELS]) {
    size_t needed = motion_luma_bytes(mode), stride;
    uint32_t across, down;
    if (yuyv == NULL || luma == NULL || needed == 0 || bytes < needed) {
        return false;
    }
    across = mode->width / MOTION_W;
    down = mode->height / MOTION_H;
    stride = (size_t)mode->width * 2u;
    for (uint32_t y = 0; y < MOTION_H; y++) {
        const uint8_t *band = yuyv + (size_t)y * down * stride;
        for (uint32_t x = 0; x < MOTION_W; x++) {
            luma[y * MOTION_W + x] = block_mean(band + (size_t)x * across * 2u, across, down, stride);
        }
    }
    return true;
}
