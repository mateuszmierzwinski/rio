/* lore: the stages by the flight's steps, how a stage turns, its line's coming and going, the opening's scenes, the words of a flight's end. */
#include "lore.h"

#include <string.h>

#include "check.h"
#include "riskybirds.h"

static void test_the_stages_begin_in_order(void) {
    CHECK(lore_stage_start(0) == 0);
    for (uint32_t stage = 1; stage < LORE_STAGES; stage++) {
        CHECK(lore_stage_start(stage) > lore_stage_start(stage - 1u) + LORE_TURN);
    }
    CHECK(lore_stage_start(LORE_STAGES + 7u) == lore_stage_start(LORE_STAGES - 1u));
}

static void test_a_step_has_one_stage(void) {
    CHECK(lore_stage_at(0) == LORE_HOME_MARSH);
    for (uint32_t stage = 1; stage < LORE_STAGES; stage++) {
        CHECK(lore_stage_at(lore_stage_start(stage) - 1u) == stage - 1u);
        CHECK(lore_stage_at(lore_stage_start(stage)) == stage);
    }
    CHECK(lore_stage_at(UINT32_MAX) == LORE_MORNING_SHORE);
}

/* Land comes when the difficulty has stopped rising, and not before. */
static void test_the_stages_keep_step_with_the_difficulty(void) {
    uint32_t land = lore_stage_start(LORE_MORNING_SHORE);
    CHECK(riskybirds_pace(land) == riskybirds_pace(land * 10u));
    CHECK(riskybirds_tallest(land) == riskybirds_tallest(land * 10u));
    CHECK(riskybirds_pace(lore_stage_start(LORE_MOON_ROAD)) < riskybirds_pace(land));
}

static void test_a_stage_turns_into_itself(void) {
    uint32_t start = lore_stage_start(LORE_STORM_FRONT);
    CHECK(lore_share_at(0) == LORE_SHARE_WHOLE);
    CHECK(lore_share_at(start - 1u) == LORE_SHARE_WHOLE);
    CHECK(lore_share_at(start) == 0);
    CHECK(lore_share_at(start + LORE_TURN / 2u) == LORE_SHARE_WHOLE / 2);
    CHECK(lore_share_at(start + LORE_TURN) == LORE_SHARE_WHOLE);
    CHECK(lore_share_at(UINT32_MAX) == LORE_SHARE_WHOLE);
    for (uint32_t since = 1; since <= LORE_TURN; since++) {
        CHECK(lore_share_at(start + since) >= lore_share_at(start + since - 1u));
    }
}

static void test_every_stage_has_its_words(void) {
    for (uint32_t stage = 0; stage < LORE_STAGES; stage++) {
        CHECK(strlen(lore_stage_name(stage)) > 3u && strlen(lore_stage_line(stage)) > 10u);
    }
    CHECK(lore_stage_name(99) == lore_stage_name(LORE_STAGES - 1u));
    CHECK(lore_stage_line(99) == lore_stage_line(LORE_STAGES - 1u));
}

static void test_a_line_comes_and_goes(void) {
    const uint32_t whole = LORE_LINE_FROM + LORE_LINE_RISE, falls = whole + LORE_LINE_STAY, gone = falls + LORE_LINE_FALL;
    CHECK(lore_line_alpha(0) == 0 && lore_line_alpha(LORE_LINE_FROM - 1u) == 0);
    CHECK(lore_line_alpha(LORE_LINE_FROM + LORE_LINE_RISE / 2u) > 100 && lore_line_alpha(LORE_LINE_FROM + LORE_LINE_RISE / 2u) < 155);
    CHECK(lore_line_alpha(whole) == 255 && lore_line_alpha(falls - 1u) == 255);
    CHECK(lore_line_alpha(falls + LORE_LINE_FALL / 2u) > 100 && lore_line_alpha(falls + LORE_LINE_FALL / 2u) < 155);
    CHECK(lore_line_alpha(gone - 1u) < 10 && lore_line_alpha(gone) == 0);
    CHECK(lore_line_alpha(UINT32_MAX) == 0);
    CHECK(gone < LORE_TURN + 60u); /* the line is gone soon after the stage has turned */
}

static void test_the_opening_has_its_scenes(void) {
    CHECK(lore_scene_at(0) == 0 && lore_scene_at(LORE_SCENE_STEPS - 1u) == 0 && lore_scene_at(LORE_SCENE_STEPS) == 1);
    CHECK(lore_scene_at(LORE_SCENES * LORE_SCENE_STEPS - 1u) == LORE_SCENES - 1u);
    CHECK(lore_scene_at(LORE_SCENES * LORE_SCENE_STEPS) == LORE_SCENES && lore_scene_at(UINT32_MAX) == LORE_SCENES);
    CHECK(lore_scene_alpha(0) == 0 && lore_scene_alpha(LORE_SCENE_FADE) == 255);
    CHECK(lore_scene_alpha(LORE_SCENE_STEPS / 2u) == 255 && lore_scene_alpha(LORE_SCENE_STEPS - 1u) < 20);
    CHECK(lore_scene_alpha(LORE_SCENES * LORE_SCENE_STEPS + 5u) == 0);
    for (uint32_t scene = 0; scene < LORE_SCENES; scene++) {
        CHECK(strlen(lore_scene_title(scene)) > 3u && strlen(lore_scene_line(scene)) > 10u);
        CHECK(lore_scene_stage(scene) < LORE_STAGES);
    }
    CHECK(lore_scene_title(99) == lore_scene_title(LORE_SCENES - 1u) && lore_scene_stage(99) == lore_scene_stage(LORE_SCENES - 1u));
}

static void test_the_words_of_a_flights_end(void) {
    char words[LORE_EPITAPH];
    CHECK(lore_epitaph(LORE_OPEN_WATER, 5, words, sizeof words) == strlen("Lost over open water with five"));
    CHECK(strcmp(words, "Lost over open water with five") == 0);
    (void)lore_epitaph(LORE_MORNING_SHORE, 9, words, sizeof words);
    CHECK(strcmp(words, "Reached the Morning Shore with nine") == 0);
    (void)lore_epitaph(LORE_HOME_MARSH, 1, words, sizeof words);
    CHECK(strcmp(words, "Lost over the home marsh, alone") == 0);
    (void)lore_epitaph(LORE_STORM_FRONT, 0, words, sizeof words);
    CHECK(strcmp(words, "Lost in the storm, alone") == 0);
}

static void test_words_that_do_not_fit_are_cut(void) {
    char words[LORE_EPITAPH], small[8];
    CHECK(lore_epitaph(LORE_MOON_ROAD, 400, words, sizeof words) > 0 && strstr(words, "with nine") != NULL);
    CHECK(lore_epitaph(99, 3, words, sizeof words) > 0 && strstr(words, "Morning Shore") != NULL);
    CHECK(lore_epitaph(LORE_OPEN_WATER, 5, small, sizeof small) == sizeof small - 1u && strcmp(small, "Lost ov") == 0);
    small[0] = 'x';
    CHECK(lore_epitaph(LORE_OPEN_WATER, 5, small, 0) == 0 && small[0] == 'x');
}

int main(void) {
    test_the_stages_begin_in_order();
    test_a_step_has_one_stage();
    test_the_stages_keep_step_with_the_difficulty();
    test_a_stage_turns_into_itself();
    test_every_stage_has_its_words();
    test_a_line_comes_and_goes();
    test_the_opening_has_its_scenes();
    test_the_words_of_a_flights_end();
    test_words_that_do_not_fit_are_cut();
    return failures;
}
