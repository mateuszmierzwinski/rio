#include "painting.h"

#include "effects.h"

#define STEM_SWING_PX 420 /* the stem winds from side to side once in this much height */
#define STEM_SWING 26     /* and this far each way */

canvas_color painting_colour(struct weather_rgb colour, uint8_t alpha) {
    return canvas_rgba(colour.r, colour.g, colour.b, alpha);
}

int32_t painting_row(const struct painting *p, int32_t height) {
    return PAINTING_H - (height - p->g->foot) / 256;
}

void painting_oval(struct canvas *c, int32_t x, int32_t y, int32_t across, int32_t down, canvas_color colour) {
    canvas_round_rect(c, (struct canvas_rect){x - across, y - down, 2 * across, 2 * down}, across < down ? across : down, colour);
}

int32_t painting_swing(uint32_t clock, uint32_t period, int32_t most) {
    uint32_t phase = clock % period, half = period / 2u;
    return (int32_t)(phase < half ? phase : period - phase) * most / (int32_t)half;
}

int32_t painting_stem_x(int32_t height_px) {
    uint32_t along = (uint32_t)(height_px < 0 ? 0 : height_px);
    return PAINTING_W / 2 - STEM_SWING + painting_swing(along, STEM_SWING_PX, 2 * STEM_SWING);
}

void painting_field(struct canvas *field, const struct leafleap *g) {
    const struct painting p = {.c = field, .g = g, .palette = weather_palette_at(g->foot / 256 + PAINTING_H / 2)};
    sky_paint(&p);
    stalk_paint(&p);
    kip_paint(&p);
    mist_paint(&p);
}
