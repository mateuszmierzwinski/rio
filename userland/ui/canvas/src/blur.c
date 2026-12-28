#include <stdlib.h>

#include "list.h"
#include "effects.h"

#define RADIUS_MAX 255 /* a sum of 511 bytes times the reciprocal stays in 64 bits with room */

/* A pixel's four bytes added to (sign 1) or taken from (sign -1) the sums. */
static void account(uint32_t sum[4], uint32_t p, uint32_t sign) {
    sum[0] += sign * (p & 0xffu), sum[1] += sign * (p >> 8 & 0xffu);
    sum[2] += sign * (p >> 16 & 0xffu), sum[3] += sign * (p >> 24);
}

/* The sums divided by the box's width: by a 2^24 reciprocal, not a divide.
 * Measured: the four divides a pixel made a 600 x 400 shadow take 0.5 s on the
 * U74 (canvas_bench, 2026-12-21). */
static uint32_t mean(const uint32_t sum[4], uint64_t inv, uint32_t half) {
    return (uint32_t)(((sum[0] + half) * inv) >> 24) | (uint32_t)(((sum[1] + half) * inv) >> 24) << 8 |
           (uint32_t)(((sum[2] + half) * inv) >> 24) << 16 | (uint32_t)(((sum[3] + half) * inv) >> 24) << 24;
}

/* One box pass along a line of n pixels `step` apart, through `tmp`: each
 * pixel becomes the mean of the 2 x radius + 1 around it, the ends repeated.
 * Running sums, so the cost does not grow with the radius. */
static void box_line(uint32_t *line, int32_t n, int32_t step, int32_t radius, uint32_t *tmp) {
    uint32_t sum[4] = {0}, width = 2u * (uint32_t)radius + 1u;
    uint64_t inv = ((1ull << 24) + width - 1u) / width;
    if (n <= 0) {
        return;
    }
    for (int32_t i = 0; i < n; i++) {
        tmp[i] = line[(int64_t)i * step];
    }
    for (int32_t i = -radius; i <= radius; i++) {
        account(sum, tmp[i < 0 ? 0 : i >= n ? n - 1 : i], 1u);
    }
    for (int32_t i = 0; i < n; i++) {
        line[(int64_t)i * step] = mean(sum, inv, width / 2u);
        account(sum, tmp[i + radius + 1 >= n ? n - 1 : i + radius + 1], 1u);
        account(sum, tmp[i - radius < 0 ? 0 : i - radius], (uint32_t)-1);
    }
}

int canvas_blur(struct canvas *c, struct canvas_rect r, int32_t radius, int32_t passes) {
    if (canvas_say_cannot(c)) {
        return 0;
    }
    uint32_t *tmp;
    r = canvas_clip(c, r);
    radius = radius > RADIUS_MAX ? RADIUS_MAX : radius;
    if (radius <= 0 || passes <= 0 || r.w == 0) {
        return 0;
    }
    tmp = malloc((size_t)(r.w > r.h ? r.w : r.h) * sizeof *tmp);
    if (tmp == NULL) {
        return -1;
    }
    for (int32_t p = 0; p < passes; p++) {
        for (int32_t y = r.y; y < r.y + r.h; y++) {
            box_line(c->px + (int64_t)y * c->stride + r.x, r.w, 1, radius, tmp);
        }
        for (int32_t x = r.x; x < r.x + r.w; x++) {
            box_line(c->px + (int64_t)r.y * c->stride + x, r.h, c->stride, radius, tmp);
        }
    }
    free(tmp);
    return 0;
}
