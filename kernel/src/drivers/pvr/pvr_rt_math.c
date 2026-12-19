/* pvr_rt_math — see pvr_rt_math.h. */
#include "drivers/pvr/pvr_rt_math.h"

#include "core/errno.h"
#include "pvr_rogue_cr_defs.h"
#include "pvr_rogue_cr_defs_client.h"

/* A value in its field of a register; what does not fit is cut off. */
#define FIELD(reg, name, value) (((u32)(value) << ROGUE_CR_##reg##_##name##_SHIFT) & ~(u32)ROGUE_CR_##reg##_##name##_CLRMSK)

static uint32_t up_to(uint32_t x, uint32_t of) {
    return (x + of - 1u) / of * of;
}

static uint32_t divided_up(uint32_t x, uint32_t by) {
    return x / by + (x % by != 0 ? 1u : 0u);
}

/* Macrotiles, the largest steps of the tiling: up to three edges each way. */
struct tiling {
    uint32_t x[3], y[3];
    uint32_t last_x, last_y; /* tile */
};

static struct tiling tiling_of(const struct pvr_device *core, uint32_t width, uint32_t height) {
    uint32_t nx = divided_up(width, (uint32_t)core->features.tile_size_x);
    uint32_t ny = divided_up(height, (uint32_t)core->features.tile_size_y);
    struct tiling t = {.last_x = nx - 1u, .last_y = ny - 1u};
    if (core->features.has_simple_parameter_format_version) {
        t.x[0] = divided_up(nx, 8) * 2u;
        t.y[0] = divided_up(ny, 8) * 2u;
        t.last_x = up_to(nx, 2) - 1u;
        t.last_y = up_to(ny, 2) - 1u;
        return t;
    }
    for (uint32_t i = 0; i < 3u; i++) {
        t.x[i] = up_to(divided_up(nx, 4), 4) * (i + 1u);
        t.y[i] = up_to(divided_up(ny, 4), 4) * (i + 1u);
    }
    return t;
}

/* Where in a pixel its samples are, in sixteenths: 4 bits for each x and y.
 * `flipped`: for a picture that is drawn upside down. */
static uint64_t sample_places(uint32_t log2_samples, bool flipped) {
    static const uint8_t x[4][8] = {{8}, {12, 4}, {6, 14, 2, 10}, {9, 7, 13, 5, 3, 1, 11, 15}};
    static const uint8_t y[4][8] = {{8}, {12, 4}, {2, 6, 10, 14}, {5, 11, 9, 3, 13, 7, 15, 1}};
    uint64_t v = 0;
    for (uint32_t i = 0; i < 8u; i++) {
        uint32_t down = flipped ? (16u - y[log2_samples][i]) & 15u : y[log2_samples][i];
        v |= (uint64_t)(x[log2_samples][i] | down << 4) << (8u * i);
    }
    return v;
}

static uint32_t antialiasing(uint32_t per_pixel, uint32_t samples) {
    switch (per_pixel) {
    case 1:
        return (samples >= 2 ? ROGUE_CR_TE_AA_Y_EN : 0u) | (samples >= 4 ? ROGUE_CR_TE_AA_X_EN : 0u);
    case 2:
        return (samples >= 2 ? ROGUE_CR_TE_AA_X2_EN : 0u) | (samples >= 4 ? ROGUE_CR_TE_AA_Y_EN : 0u) |
               (samples >= 8 ? ROGUE_CR_TE_AA_X_EN : 0u);
    default:
        return (samples >= 2 ? ROGUE_CR_TE_AA_X2_EN : 0u) | (samples >= 4 ? ROGUE_CR_TE_AA_Y2_EN : 0u) |
               (samples >= 8 ? ROGUE_CR_TE_AA_Y_EN : 0u);
    }
}

static uint32_t macrotile_size(uint32_t per_pixel, uint32_t samples, const struct tiling *t) {
    bool double_x = (per_pixel == 1 && samples >= 4) || (per_pixel == 2 && samples >= 8);
    bool double_y = (per_pixel == 1 && samples >= 2) || (per_pixel == 2 && samples >= 4) ||
                    (per_pixel == 4 && samples >= 8);
    return FIELD(ISP_MTILE_SIZE, X, t->x[0] << (double_x ? 1 : 0)) |
           FIELD(ISP_MTILE_SIZE, Y, t->y[0] << (double_y ? 1 : 0));
}

int pvr_rt_math(const struct pvr_device *core, uint32_t width, uint32_t height, uint32_t samples,
                struct rogue_fwif_hwrtdata_common *out) {
    uint32_t per_pixel = (uint32_t)core->features.isp_samples_per_pixel, log2_samples;
    const struct tiling t = tiling_of(core, width, height);
    if (samples == 0 || samples > 15u || (per_pixel != 1 && per_pixel != 2 && per_pixel != 4)) {
        return KERR_INVAL;
    }
    log2_samples = 31u - (uint32_t)__builtin_clz(samples);
    out->multi_sample_ctl = sample_places(log2_samples, false);
    out->flipped_multi_sample_ctl = sample_places(log2_samples, true);
    out->mtile_stride = t.x[0] * t.y[0];
    out->teaa = antialiasing(per_pixel, samples);
    out->screen_pixel_max = FIELD(PPP_SCREEN, PIXXMAX, width - 1u) | FIELD(PPP_SCREEN, PIXYMAX, height - 1u);
    out->te_screen = FIELD(TE_SCREEN, XMAX, t.last_x) | FIELD(TE_SCREEN, YMAX, t.last_y);
    out->te_mtile1 = FIELD(TE_MTILE1, X1, t.x[0]) | FIELD(TE_MTILE1, X2, t.x[1]) | FIELD(TE_MTILE1, X3, t.x[2]);
    out->te_mtile2 = FIELD(TE_MTILE2, Y1, t.y[0]) | FIELD(TE_MTILE2, Y2, t.y[1]) | FIELD(TE_MTILE2, Y3, t.y[2]);
    out->isp_mtile_size = macrotile_size(per_pixel, samples, &t);
    return KERR_OK;
}
