/* The 3D effect and its parameters over a streams area of the test's own
 * making (soundeffect.h): what is read is checked, what is asked for is
 * stored in the order soundd follows. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "soundeffect.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static struct streams_area *area;

static void test_an_area_nobody_set_is_none(void) {
    struct effect_choice now;
    soundeffect_now(area, &now);
    CHECK(now.effect == effect_at(0) && now.effect->params == 0);
}

static void test_a_choice_asked_for_is_read_back(void) {
    struct effect_choice want, now;
    effect_choice_defaults(&want, effect_named("matrix_steer"));
    want.value[2] = 0.8f;
    soundeffect_ask(area, &want);
    CHECK(strcmp(streams_effect(atomic_load(&area->effect)), "matrix_steer") == 0);
    CHECK(atomic_load(&area->effect_params_for) == atomic_load(&area->effect) && atomic_load(&area->effect_params_serial) == 1u);
    soundeffect_now(area, &now);
    CHECK(now.effect == want.effect && memcmp(now.value, want.value, sizeof want.value) == 0);
    effect_choice_defaults(&want, NULL);
    soundeffect_ask(area, &want);
    soundeffect_now(area, &now);
    CHECK(now.effect == effect_at(0) && atomic_load(&area->effect) == 1u && atomic_load(&area->effect_params_serial) == 2u);
}

/* Whatever a program stored: nonsense reads as none, or as the default. */
static void test_nonsense_in_the_area(void) {
    struct effect_choice want, now;
    effect_choice_defaults(&want, effect_named("spectralx"));
    soundeffect_ask(area, &want);
    atomic_store(&area->effect_param[0], 0x7fc00000u);              /* NaN */
    atomic_store(&area->effect_param[1], effect_param_word(1e9f));   /* far past the end */
    soundeffect_now(area, &now);
    CHECK(now.effect == want.effect && now.value[0] == 0.35f && now.value[1] == 1.0f);
    atomic_store(&area->effect_params_for, 3u); /* the words are another effect's: the defaults */
    soundeffect_now(area, &now);
    CHECK(now.effect == want.effect && now.value[1] == want.value[1]);
    atomic_store(&area->effect, 0xdeadbeefu);
    soundeffect_now(area, &now);
    CHECK(now.effect == effect_at(0));
    atomic_store(&area->effect, 6u); /* deep_field: an effect, and not one that is offered */
    soundeffect_now(area, &now);
    CHECK(now.effect == effect_at(0));
}

static void test_an_effect_without_a_word_is_not_asked_for(void) {
    static const struct effect unknown = {"nosuch", "No such", 0, {{0}}};
    struct effect_choice want = {.effect = &unknown};
    uint32_t before = atomic_load(&area->effect), serial = atomic_load(&area->effect_params_serial);
    soundeffect_ask(area, &want);
    CHECK(atomic_load(&area->effect) == before && atomic_load(&area->effect_params_serial) == serial);
}

/* Every offered effect has a word in the area (the two lists agree). */
static void test_every_offered_effect_can_be_asked_for(void) {
    struct effect_choice want, now;
    for (uint32_t i = 0; i < effects_offered(); i++) {
        effect_choice_defaults(&want, effect_at(i));
        soundeffect_ask(area, &want);
        soundeffect_now(area, &now);
        CHECK(now.effect == effect_at(i));
    }
}

int main(void) {
    area = calloc(1, sizeof *area);
    test_an_area_nobody_set_is_none();
    test_a_choice_asked_for_is_read_back();
    test_nonsense_in_the_area();
    test_an_effect_without_a_word_is_not_asked_for();
    test_every_offered_effect_can_be_asked_for();
    free(area);
    return failures != 0;
}
