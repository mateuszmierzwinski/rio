/* painting: the pictures themselves into a canvas in memory: every stage's
 * sky, Kip where the climb has Kip, every kind of leaf, the mist, the
 * outline's panel with its signs, and the cards; all inside their canvas. */
#include "painting.h"

#include <stdlib.h>
#include <string.h>

#include "cards.h"
#include "check.h"
#include "frames.h"
#include "weather.h"

#define GUARD 8
#define GUARD_COLOUR 0x12345678u
#define PIXELS (PAINTING_W * PAINTING_H)

static struct canvas field;
static uint32_t *pixels;
static uint32_t *kept; /* a picture set aside to compare with */
static struct canvas_font font;
static struct leafleap climb;
static struct motion kit;

static void keep(void) {
    memcpy(kept, field.px, PIXELS * sizeof *kept);
}

/* How many of the field's pixels inside `box` differ from the picture kept. */
static uint32_t differing_in(struct canvas_rect box) {
    uint32_t count = 0;
    for (int32_t y = box.y; y < box.y + box.h; y++) {
        for (int32_t x = box.x; x < box.x + box.w; x++) {
            count += field.px[y * PAINTING_W + x] != kept[y * PAINTING_W + x] ? 1u : 0u;
        }
    }
    return count;
}

static uint32_t differing(void) {
    return differing_in((struct canvas_rect){0, 0, PAINTING_W, PAINTING_H});
}

/* The box around Kip's feet at (x, y) of the field, cut to the field. */
static struct canvas_rect around(int32_t x, int32_t y) {
    return canvas_clip(&field, (struct canvas_rect){x - 30, y - 60, 60, 70});
}

static void test_every_stage_is_painted_whole_and_inside_the_canvas(void) {
    for (uint32_t stage = 0; stage < WEATHER_STAGES; stage++) {
        leafleap_new(&climb, 3);
        climb.foot = LEAFLEAP_PX(weather_stage_start(stage) + WEATHER_TURN);
        climb.reached = stage * 30u;
        memset(field.px, 0, PIXELS * sizeof *field.px);
        painting_field(&field, &climb);
        for (int32_t i = 0; i < PIXELS; i++) {
            if (field.px[i] >> 24 != 0xffu) {
                CHECK(field.px[i] >> 24 == 0xffu); /* the sky covers the whole field, opaque */
                break;
            }
        }
        CHECK(frames_guard_is_whole(pixels, GUARD, GUARD_COLOUR));
        if (stage != 0) {
            CHECK(differing() > (uint32_t)PIXELS / 2u); /* a stage looks like no other */
        }
        keep();
    }
}

static void test_the_same_climb_is_the_same_picture(void) {
    frames_climb_to(&climb, 9, 12);
    painting_field(&field, &climb);
    keep();
    painting_field(&field, &climb);
    CHECK(differing() == 0);
}

static void test_kip_is_painted_where_the_climb_has_kip(void) {
    int32_t x, y;
    leafleap_new(&climb, 4);
    x = climb.x / 256, y = PAINTING_H - LEAFLEAP_MEADOW / 256;
    painting_field(&field, &climb);
    keep();
    climb.x += LEAFLEAP_PX(120);
    painting_field(&field, &climb);
    CHECK(differing_in(around(x, y)) > 300u && differing_in(around(x + 120, y)) > 300u);
    CHECK(differing() == differing_in(around(x, y)) + differing_in(around(x + 120, y))); /* and nothing else moved */
    keep();
    climb.crouch = true;
    painting_field(&field, &climb);
    CHECK(differing_in(around(x + 120, y)) > 100u); /* a crouch is seen */
    keep();
    climb.facing = -1;
    painting_field(&field, &climb);
    CHECK(differing_in(around(x + 120, y)) > 50u); /* and which way Kip looks */
}

static void test_every_kind_of_leaf_has_its_own_look(void) {
    struct leafleap_leaf *leaf;
    frames_climb_to(&climb, 9, 4);
    frames_stand_on(&climb, 4);
    leaf = &climb.leaf[6];
    leaf->kind = LEAFLEAP_PLAIN;
    painting_field(&field, &climb);
    for (uint32_t kind = LEAFLEAP_SWAYING; kind <= LEAFLEAP_DRY; kind++) {
        keep();
        leaf->kind = (enum leafleap_kind)kind;
        painting_field(&field, &climb);
        CHECK(differing() > 200u);
    }
    keep();
    leaf->stood = LEAFLEAP_WILT_STEPS;
    leaf->fell = climb.ticks - 3u; /* dropped three steps ago: lower, and off its shoot */
    painting_field(&field, &climb);
    CHECK(differing() > 400u && frames_guard_is_whole(pixels, GUARD, GUARD_COLOUR));
}

static void test_the_mist_shows_from_its_leaf_on(void) {
    struct canvas_rect foot = {0, PAINTING_H - 60, PAINTING_W, 60};
    frames_climb_to(&climb, 9, 6);
    painting_field(&field, &climb);
    keep();
    climb.reached = LEAFLEAP_MIST_FROM;
    painting_field(&field, &climb);
    CHECK(differing_in(foot) > (uint32_t)(foot.w * foot.h) * 3u / 4u && differing() < (uint32_t)PIXELS / 4u);
}

static void test_a_climb_s_end_is_kip_under_a_parachute(void) {
    frames_climb_to(&climb, 9, 12);
    painting_field(&field, &climb);
    keep();
    climb.over = true;
    climb.over_steps = 200;
    painting_field(&field, &climb);
    CHECK(differing_in((struct canvas_rect){0, 80, PAINTING_W, 160}) > 800u);
    CHECK(frames_guard_is_whole(pixels, GUARD, GUARD_COLOUR));
}

/* The outline's own colour, counted in a part of the field. */
static uint32_t lit_in(struct canvas_rect part) {
    uint32_t lit = 0;
    for (int32_t y = part.y; y < part.y + part.h; y++) {
        for (int32_t x = part.x; x < part.x + part.w; x++) {
            lit += canvas_get(&field, x, y) == canvas_rgba(150, 255, 214, 255) ? 1u : 0u;
        }
    }
    return lit;
}

static void test_the_panel_shows_the_outline_and_the_signs(void) {
    struct painting_panel panel = {.outline = kit.outline};
    struct canvas_rect whole = painting_panel_place(false), small = painting_panel_place(true);
    struct canvas_rect framed = {whole.x - 2, whole.y - 2, whole.w + 4, whole.h + 4};
    struct canvas_rect signs = {whole.x, whole.y + 4 + MOTION_H, whole.w, 30};
    leafleap_new(&climb, 4);
    painting_field(&field, &climb);
    keep();
    painting_panel(&field, &panel);
    CHECK(differing() == differing_in(framed) && differing() > (uint32_t)(whole.w * whole.h) * 9u / 10u); /* the plate in its frame, and nothing else */
    CHECK(lit_in((struct canvas_rect){whole.x + 4 + MOTION_W / 2 - 16, whole.y + 4 + 30, 32, 80}) > 100u); /* the player, in the middle */
    CHECK(lit_in((struct canvas_rect){whole.x + 4, whole.y + 4 + 30, 32, 80}) == 0);
    keep();
    panel.reading = (struct steer_reading){.left = true, .jump = true, .crouch = true, .right = true};
    painting_field(&field, &climb);
    painting_panel(&field, &panel);
    CHECK(differing() == differing_in(signs) && differing() > 300u); /* four signs lit, and nothing else */
    painting_field(&field, &climb);
    keep();
    panel.steering = true;
    painting_panel(&field, &panel);
    CHECK(small.w < whole.w && small.h < whole.h && small.y + small.h == whole.y + whole.h);
    CHECK(differing() <= (uint32_t)((small.w + 4) * (small.h + 4)) && differing_in(small) > (uint32_t)(small.w * small.h) / 2u);
}

static void test_no_outline_is_no_panel(void) {
    const struct painting_panel panel = {.outline = NULL, .reading = {.left = true}, .steering = true};
    leafleap_new(&climb, 4);
    painting_field(&field, &climb);
    keep();
    painting_panel(&field, &panel);
    CHECK(differing() == 0);
}

static void test_the_cards_are_drawn_when_they_are_due(void) {
    leafleap_new(&climb, 4);
    painting_field(&field, &climb);
    keep();
    cards_height(&field, &font, 0);
    cards_plate(&field, &font, CARDS_TOP, "");
    cards_plate(&field, &font, CARDS_TOP, NULL);
    cards_end(&field, &font, &climb, 10); /* not over */
    climb.over = true;
    climb.over_steps = CARDS_END_AFTER - 1u;
    cards_end(&field, &font, &climb, 10); /* over, and Kip is still seen floating */
    CHECK(differing() == 0);
    cards_title(&field, &font);
    CHECK(differing() > 1500u);
    keep();
    cards_height(&field, &font, 37);
    CHECK(differing() > 200u && differing() == differing_in((struct canvas_rect){0, 56, 160, 40}));
    keep();
    climb.over_steps = CARDS_END_AFTER;
    climb.reached = 37;
    cards_end(&field, &font, &climb, 10);
    CHECK(differing() > 40000u && frames_guard_is_whole(pixels, GUARD, GUARD_COLOUR));
    CHECK(cards_is_a_new_best(37, 10) && !cards_is_a_new_best(10, 10) && !cards_is_a_new_best(0, 0));
}

static void test_a_plate_s_words_always_fit_the_field(void) {
    static const char longest[] = "Another program is using the camera, and this line goes on and on, far beyond what a "
                                  "field of four hundred and eighty pixels could ever hold at the plate's own size.";
    leafleap_new(&climb, 4);
    painting_field(&field, &climb);
    keep();
    cards_plate(&field, &font, CARDS_TOP, longest);
    CHECK(differing() > 3000u && differing() == differing_in((struct canvas_rect){8, CARDS_TOP, PAINTING_W - 16, 34}));
    keep();
    cards_plate(&field, &font, CARDS_MIDDLE, "Paused.");
    CHECK(differing() > 500u && differing() == differing_in((struct canvas_rect){PAINTING_W / 2 - 60, CARDS_MIDDLE, 120, 34}));
}

int main(void) {
    pixels = frames_canvas(&field, GUARD, GUARD_COLOUR);
    kept = malloc(PIXELS * sizeof *kept);
    CHECK(pixels != NULL && kept != NULL && frames_font(&font));
    if (failures != 0) {
        return failures;
    }
    frames_player(&kit, false);
    test_every_stage_is_painted_whole_and_inside_the_canvas();
    test_the_same_climb_is_the_same_picture();
    test_kip_is_painted_where_the_climb_has_kip();
    test_every_kind_of_leaf_has_its_own_look();
    test_the_mist_shows_from_its_leaf_on();
    test_a_climb_s_end_is_kip_under_a_parachute();
    test_the_panel_shows_the_outline_and_the_signs();
    test_no_outline_is_no_panel();
    test_the_cards_are_drawn_when_they_are_due();
    test_a_plate_s_words_always_fit_the_field();
    free(kept);
    free(pixels);
    return failures;
}
