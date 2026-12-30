#include "lore.h"

#include <stdio.h>

/* One stage of the crossing. */
struct lore_chapter {
    uint32_t start; /* the step it begins at */
    const char *name;
    const char *line;
    const char *end; /* how a flight that ended here is told */
};

/* The stages begin with the difficulty's steps: the pace tops out near step
 * 10240 and the hazards' height at 8000, and land comes when both have. */
static const struct lore_chapter chapters[LORE_STAGES] = {
    {0u, "The Home Marsh", "Dusk. The reeds are cold already, and the old birds have turned east.", "Lost over the home marsh"},
    {1500u, "Open Water", "The first stars, and no shore on either side.", "Lost over open water"},
    {4200u, "The Storm Front", "The swells are the water remembering every flock it kept.", "Lost in the storm"},
    {7500u, "The Moon Road", "Deep night. The moon lays a road for those who stay low.", "Lost on the moon road"},
    {10500u, "The Morning Shore", "First light. Whoever is still here is counted.", "Reached the Morning Shore"},
};

/* One picture of the opening. */
struct lore_scene {
    uint32_t stage;
    const char *title;
    const char *line;
};

static const struct lore_scene scenes[LORE_SCENES] = {
    {LORE_HOME_MARSH, "The Reedhome", "Before the frost the marsh birds leave, and cross the Wide Water in one night."},
    {LORE_STORM_FRONT, "The Wide Water", "The swells remember. The calm air above is the haven: safe, and it carries nobody across."},
    {LORE_MORNING_SHORE, "The Morning Shore", "Whoever is still in the flock at first light is counted. Lead them."},
};

static const char *const numbers[] = {"none", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine"};

static uint32_t stage_or_last(uint32_t stage) {
    return stage < LORE_STAGES ? stage : LORE_STAGES - 1u;
}

static uint32_t scene_or_last(uint32_t scene) {
    return scene < LORE_SCENES ? scene : LORE_SCENES - 1u;
}

uint32_t lore_stage_start(uint32_t stage) {
    return chapters[stage_or_last(stage)].start;
}

uint32_t lore_stage_at(uint32_t ticks) {
    uint32_t stage = 0;
    while (stage + 1u < LORE_STAGES && ticks >= chapters[stage + 1u].start) {
        stage++;
    }
    return stage;
}

int32_t lore_share_at(uint32_t ticks) {
    uint32_t stage = lore_stage_at(ticks), since = ticks - chapters[stage].start;
    if (stage == 0 || since >= LORE_TURN) {
        return LORE_SHARE_WHOLE;
    }
    return (int32_t)(since * (uint32_t)LORE_SHARE_WHOLE / LORE_TURN);
}

const char *lore_stage_name(uint32_t stage) {
    return chapters[stage_or_last(stage)].name;
}

const char *lore_stage_line(uint32_t stage) {
    return chapters[stage_or_last(stage)].line;
}

/* A ramp from 0 to 255 over `whole` steps, at step `at` of it. */
static uint8_t ramp(uint32_t at, uint32_t whole) {
    return at >= whole ? 255u : (uint8_t)(at * 255u / whole);
}

uint8_t lore_line_alpha(uint32_t since) {
    const uint32_t stays = LORE_LINE_FROM + LORE_LINE_RISE, falls = stays + LORE_LINE_STAY;
    if (since < LORE_LINE_FROM || since >= falls + LORE_LINE_FALL) {
        return 0;
    }
    if (since < stays) {
        return ramp(since - LORE_LINE_FROM, LORE_LINE_RISE);
    }
    return since < falls ? 255u : (uint8_t)(255u - ramp(since - falls, LORE_LINE_FALL));
}

uint32_t lore_scene_at(uint32_t clock) {
    uint32_t scene = clock / LORE_SCENE_STEPS;
    return scene < LORE_SCENES ? scene : LORE_SCENES;
}

uint8_t lore_scene_alpha(uint32_t clock) {
    uint32_t into = clock % LORE_SCENE_STEPS, left = LORE_SCENE_STEPS - into;
    if (lore_scene_at(clock) == LORE_SCENES) {
        return 0;
    }
    return ramp(into < left ? into : left, LORE_SCENE_FADE);
}

const char *lore_scene_title(uint32_t scene) {
    return scenes[scene_or_last(scene)].title;
}

const char *lore_scene_line(uint32_t scene) {
    return scenes[scene_or_last(scene)].line;
}

uint32_t lore_scene_stage(uint32_t scene) {
    return scenes[scene_or_last(scene)].stage;
}

size_t lore_epitaph(uint32_t stage, uint32_t flock, char *words, size_t room) {
    const char *end = chapters[stage_or_last(stage)].end;
    int written;
    if (room == 0) {
        return 0;
    }
    if (flock <= 1u) {
        written = snprintf(words, room, "%s, alone", end);
    } else {
        written = snprintf(words, room, "%s with %s", end, numbers[flock < 10u ? flock : 9u]);
    }
    if (written < 0) {
        words[0] = '\0';
        return 0;
    }
    return (size_t)written < room ? (size_t)written : room - 1u;
}
