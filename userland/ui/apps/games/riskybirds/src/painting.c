#include "painting.h"

#include "brush.h"
#include "lore.h"

#define TURN_GRAIN 8 /* a turning stage's palette is made anew every this many parts of 256 */

struct palette painting_palette(uint32_t ticks, uint32_t *turn) {
    uint32_t stage = lore_stage_at(ticks);
    int32_t share = lore_share_at(ticks) / TURN_GRAIN * TURN_GRAIN;
    *turn = stage << 16 | (uint32_t)share;
    return palette_turning(stage, share);
}

/* The field lowered by the scene's dip: the same pixels from a few rows down, so that everything drawn is drawn lower. */
static struct canvas dipped(const struct canvas *field, int32_t rows) {
    struct canvas low = *field;
    rows = rows < field->height ? rows : 0;
    low.px += (int64_t)rows * field->stride;
    low.height -= rows;
    return low;
}

void painting_field(struct canvas *field, const struct riskybirds *run, const struct scene *scene) {
    struct canvas low = dipped(field, scene_dip_pixels(scene->dip));
    struct painting p = {.c = field, .run = run, .scene = scene};
    p.palette = painting_palette(run->ticks, &p.turn);
    if (low.height != field->height) {
        backdrop_paint(&p); /* the rows the dip uncovers at the top are sky */
    }
    p.c = &low;
    backdrop_paint(&p);
    world_paint_behind(&p);
    world_paint_hazards(&p);
    flock_paint(&p);
    world_paint_front(&p);
}
