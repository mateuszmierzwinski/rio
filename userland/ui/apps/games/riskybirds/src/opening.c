#include "opening.h"

#include <string.h>

#include "cards.h"
#include "lore.h"
#include "painting.h"
#include "plumage.h"
#include "scenery.h"

#define PX(n) RISKYBIRDS_PX(n)
#define DRIFT PX(2) /* the scenes glide: two pixels a step */

/* What a scene's flock does: how many, the height it flies at first, what it gains a step (below 0: rising), how much it rolls. */
struct flight_plan {
    uint32_t followers;
    int32_t height, gain, roll;
};

static const struct flight_plan plans[LORE_SCENES] = {
    {2u, PX(228), -90, PX(3)},
    {5u, PX(168), 0, PX(14)},
    {8u, PX(150), 40, PX(5)},
};

bool opening_is_over(uint32_t clock) {
    return lore_scene_at(clock) == LORE_SCENES;
}

/* The height of a scene's leader `into` steps into the scene. */
static int32_t height_at(const struct flight_plan *plan, int32_t into) {
    int32_t rolled = scenery_wave((uint32_t)(into + 4096) * 9u) * plan->roll / SCENERY_WAVE_WHOLE;
    return plan->height + plan->gain * (into < 0 ? 0 : into) + rolled;
}

/* The leader's path of the last steps, as a flight would have left it, so that the followers trail along it. */
static void lay_the_path(struct riskybirds *run, const struct flight_plan *plan, int32_t into) {
    for (uint32_t ago = 0; ago < RISKYBIRDS_TRAIL; ago++) {
        run->trail[(run->ticks - ago) % RISKYBIRDS_TRAIL] = height_at(plan, into - (int32_t)ago);
    }
    run->y = height_at(plan, into);
    run->climb = run->y - height_at(plan, into - 1);
    run->followers = plan->followers;
}

/* The Reedhome: tall reeds standing in the marsh the flock rises from. */
static void set_the_reedhome(struct riskybirds *run, int32_t into) {
    static const int32_t heights[4] = {PX(70), PX(112), PX(86), PX(58)};
    for (int32_t i = 0; i < 4; i++) {
        run->thing[i] = (struct riskybirds_thing){.kind = RISKYBIRDS_REED, .x = PX(330 + i * 84) - into * DRIFT / 2,
                                                  .width = PX(6), .height = heights[i]};
    }
}

/* The Wide Water: swells that rise as they come, and a band of wind over them. */
static void set_the_wide_water(struct riskybirds *run, int32_t into) {
    static const int32_t peaks[3] = {PX(96), PX(150), PX(118)};
    for (int32_t i = 0; i < 3; i++) {
        int32_t risen = PX(30) + into * (200 + i * 90);
        run->thing[i] = (struct riskybirds_thing){.kind = RISKYBIRDS_WAVE, .x = PX(300 + i * 190) - into * DRIFT,
                                                  .width = PX(96 + i * 12), .height = risen < peaks[i] ? risen : peaks[i]};
    }
    run->thing[3] = (struct riskybirds_thing){.kind = RISKYBIRDS_GUST, .x = PX(700) - into * DRIFT * 2, .y = PX(96),
                                              .width = PX(260), .height = PX(60), .push = 50};
}

void opening_stage(uint32_t clock, struct riskybirds *run, struct scene *scene) {
    uint32_t last = LORE_SCENES * LORE_SCENE_STEPS - 1u, at = clock < last ? clock : last;
    uint32_t which = lore_scene_at(at), stage = lore_scene_stage(which);
    int32_t into = (int32_t)(at % LORE_SCENE_STEPS);
    memset(run, 0, sizeof *run);
    scene_new_in_stage(scene, which, stage);
    run->ticks = lore_stage_start(stage) + LORE_TURN + (uint32_t)into;
    lay_the_path(run, &plans[which], into);
    if (which == 0) {
        set_the_reedhome(run, into);
    } else if (which == 1) {
        set_the_wide_water(run, into);
    }
    scene->clock = at;
    scene->scroll = (int64_t)(which + 1u) * PX(4000) + (int64_t)into * DRIFT;
    for (uint32_t bird = 0; bird < SCENE_BIRDS; bird++) {
        scene->phase[bird] = (uint32_t)into * (plans[which].gain < 0 ? PLUMAGE_CLIMB : PLUMAGE_CRUISE);
    }
}

void opening_paint(struct canvas *field, const struct canvas_font *font, uint32_t clock) {
    static struct riskybirds run;
    static struct scene scene;
    opening_stage(clock, &run, &scene);
    painting_field(field, &run, &scene);
    cards_caption(field, font, lore_scene_at(scene.clock), lore_scene_alpha(scene.clock));
}
