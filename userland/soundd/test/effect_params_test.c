/* The effects' table and everything read against it (effect_params.h): the
 * offered list, a parameter's range and slider, words from the area (which
 * any program may have written), and the kept choice's text. */
#include "effect_params.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"

static const struct effect *steer(void) {
    return effect_named("matrix_steer");
}

static const struct effect_param *param(const struct effect *e, const char *key) {
    return &e->param[effect_param_place(e, key)];
}

static void test_what_is_offered(void) {
    CHECK(effects_offered() == 6u && strcmp(effect_at(0)->key, "none") == 0 && effect_at(0)->params == 0);
    CHECK(effect_at(effects_offered()) == NULL && effect_at(0xffffffffu) == NULL);
    CHECK(effect_named("spectralx") != NULL && strcmp(effect_named("spectralx")->name, "SpectralX") == 0);
    CHECK(effect_named("deep_field") == NULL); /* not acceptable (Matt, E3.10): not offered */
    CHECK(effect_named("nosuch") == NULL && effect_named("") == NULL && effect_named(NULL) == NULL);
}

/* Every row of the table is one a slider and the area can carry. */
static void test_the_table_is_sound(void) {
    for (uint32_t i = 0; i < effects_offered(); i++) {
        const struct effect *e = effect_at(i);
        CHECK(e->params <= EFFECT_PARAMS_MAX && effect_named(e->key) == e && e->name[0] != '\0');
        CHECK(e->params == 0 || effect_param_place(e, "wet") < e->params); /* each has its wet/dry mix */
        for (uint32_t k = 0; k < e->params; k++) {
            const struct effect_param *p = &e->param[k];
            CHECK(p->min < p->max && p->step > 0.0f && effect_param_takes(p, p->def));
            CHECK(p->label[0] != '\0' && strchr(p->label, '_') == NULL && effect_param_place(e, p->key) == k);
        }
    }
}

static void test_a_parameter_by_its_key(void) {
    CHECK(effect_param_place(steer(), "surround_gain") == 0u && effect_param_place(steer(), "panorama") == 3u);
    CHECK(effect_param_place(steer(), "spatial_mix") == steer()->params); /* another effect's */
    CHECK(effect_param_place(steer(), NULL) == steer()->params && effect_param_place(effect_at(0), "wet") == 0u);
}

static void test_the_range(void) {
    const struct effect_param *p = param(steer(), "dimension"); /* -1..1 */
    CHECK(effect_param_takes(p, -1.0f) && effect_param_takes(p, 1.0f) && effect_param_takes(p, 0.25f));
    CHECK(!effect_param_takes(p, 1.001f) && !effect_param_takes(p, -3.0f));
    CHECK(!effect_param_takes(p, NAN) && !effect_param_takes(p, INFINITY) && !effect_param_takes(p, -INFINITY));
}

static void test_the_slider(void) {
    const struct effect_param *p = param(steer(), "dimension"), *treble = param(steer(), "treble_shelf_db");
    CHECK(effect_param_level(p, -1.0f) == 0 && effect_param_level(p, 0.0f) == 50 && effect_param_level(p, 1.0f) == 100);
    CHECK(effect_param_level(p, 9.0f) == 100 && effect_param_level(p, -9.0f) == 0); /* brought in */
    CHECK(effect_param_at_level(p, 0) == -1.0f && effect_param_at_level(p, 100) == 1.0f);
    CHECK(fabsf(effect_param_at_level(p, 50)) < 1e-6f && effect_param_at_level(p, 400) == 1.0f && effect_param_at_level(p, -4) == -1.0f);
    CHECK(fabsf(effect_param_at_level(treble, 51) - 6.0f) < 1e-5f); /* on a whole step of 0.5 dB */
    for (int32_t level = 0; level <= 100; level++) {
        CHECK(effect_param_takes(treble, effect_param_at_level(treble, level)));
    }
}

/* The area's words are whatever a program stored. */
static void test_a_word_from_the_area(void) {
    const struct effect_param *p = param(steer(), "centre_width"); /* 0..1 */
    float v = 0.5f;
    CHECK(effect_param_from_word(p, effect_param_word(0.75f), &v) && v == 0.75f);
    CHECK(effect_param_from_word(p, effect_param_word(1e30f), &v) && v == 1.0f);  /* past the end: the end */
    CHECK(effect_param_from_word(p, effect_param_word(-4.0f), &v) && v == 0.0f);
    CHECK(effect_param_from_word(p, effect_param_word(INFINITY), &v) && v == 1.0f);
    CHECK(effect_param_from_word(p, 0xdeadbeefu, &v) && v == 0.0f); /* a large negative number */
    v = 0.5f;
    CHECK(!effect_param_from_word(p, 0x7fc00000u, &v) && v == 0.5f); /* NaN: not taken */
    CHECK(!effect_param_from_word(p, 0xffffffffu, &v) && v == 0.5f);
}

static void test_a_choice_from_the_area(void) {
    struct effect_choice c;
    uint32_t words[EFFECT_PARAMS_MAX];
    effect_choice_defaults(&c, steer());
    for (uint32_t i = 0; i < EFFECT_PARAMS_MAX; i++) {
        words[i] = effect_param_word(c.value[i]);
    }
    CHECK(!effect_choice_take_words(&c, words)); /* as it is: nothing changed */
    words[2] = effect_param_word(0.9f), words[3] = 0x7fc00000u, words[4] = effect_param_word(77.0f);
    words[7] = effect_param_word(123.0f); /* past its parameters: never looked at */
    CHECK(effect_choice_take_words(&c, words));
    CHECK(c.value[2] == 0.9f && c.value[3] == steer()->param[3].def && c.value[4] == 1.0f && c.value[7] == 0.0f);
    effect_choice_defaults(&c, NULL);
    CHECK(c.effect == effect_at(0) && !effect_choice_take_words(&c, words)); /* none has nothing to take */
}

static void test_the_kept_choice_read(void) {
    struct effect_choice c;
    CHECK(effect_choice_parse("effect=none\n", &c) && c.effect == effect_at(0));
    CHECK(effect_choice_parse("# kept by Settings\n\neffect=matrix_steer\npanorama=0.4\nwet=0.5\n", &c));
    CHECK(c.effect == steer() && c.value[3] == 0.4f && c.value[4] == 0.5f && c.value[0] == 1.0f /* its default */);
    CHECK(effect_choice_parse("effect=spectralx", &c) && c.effect == effect_named("spectralx") && c.value[0] == 0.35f);
}

static bool damaged(const char *text) {
    struct effect_choice c;
    return !effect_choice_parse(text, &c) && c.effect == effect_at(0);
}

static void test_a_damaged_kept_choice_is_none(void) {
    char long_line[200];
    memset(long_line, 'x', sizeof long_line - 1u);
    long_line[sizeof long_line - 1u] = '\0';
    CHECK(damaged(NULL) && damaged("") && damaged("\n\n") && damaged("# nothing\n"));
    CHECK(damaged("effect=deep_field\n") && damaged("effect=nosuch\n") && damaged("effect=\n") && damaged("effect\n"));
    CHECK(damaged("wet=0.5\neffect=matrix_steer\n"));                  /* a value before its effect */
    CHECK(damaged("effect=matrix_steer\neffect=spectralx\n"));          /* said twice */
    CHECK(damaged("effect=matrix_steer\nspatial_mix=0.5\n"));           /* another effect's parameter */
    CHECK(damaged("effect=matrix_steer\nwet=1.5\n") && damaged("effect=matrix_steer\nwet=nan\n"));
    CHECK(damaged("effect=matrix_steer\nwet=0.5x\n") && damaged("effect=matrix_steer\nwet=\n"));
    CHECK(damaged("effect=matrix_steer\nwet= 0.5\n") && damaged("effect=matrix_steer\r\n"));
    CHECK(damaged("effect=none\nwet=0.5\n") && damaged("effect=matrix_steer\ngarbage\n") && damaged(long_line));
}

static void test_the_kept_choice_written_and_read_back(void) {
    struct effect_choice c, back;
    char text[EFFECT_CONF_ROOM], small[8];
    for (uint32_t i = 0; i < effects_offered(); i++) {
        effect_choice_defaults(&c, effect_at(i));
        for (uint32_t k = 0; k < c.effect->params; k++) {
            c.value[k] = effect_param_at_level(&c.effect->param[k], 37);
        }
        CHECK(effect_choice_format(&c, text, sizeof text) == strlen(text) && text[0] != '\0');
        CHECK(effect_choice_parse(text, &back) && back.effect == c.effect);
        CHECK(memcmp(back.value, c.value, sizeof c.value) == 0);
    }
    CHECK(effect_choice_format(&c, small, sizeof small) == 0); /* no room */
    effect_choice_defaults(&c, NULL);
    CHECK(effect_choice_format(&c, text, sizeof text) != 0 && strcmp(text, "effect=none\n") == 0);
}

/* A system that was never set plays with no effect (E3.10's done-when). */
static void test_what_the_server_starts_with(void) {
    struct effect_choice c;
    effect_choice_at_start(NULL, EFFECT_UNSET, &c); /* no kept choice, no -a */
    CHECK(c.effect == effect_at(0) && strcmp(c.effect->key, "none") == 0 && c.effect->params == 0);
    effect_choice_at_start("garbage", EFFECT_UNSET, &c); /* a damaged one */
    CHECK(c.effect == effect_at(0));
    effect_choice_at_start("effect=spectralx\nspatial_mix=0.6\n", EFFECT_UNSET, &c);
    CHECK(c.effect == effect_named("spectralx") && c.value[0] == 0.6f);
    effect_choice_at_start(NULL, "matrix_surround", &c); /* -a, at its defaults */
    CHECK(c.effect == effect_named("matrix_surround") && c.value[0] == 1.0f);
    effect_choice_at_start(NULL, "deep_field", &c); /* an old setting: no effect */
    CHECK(c.effect == effect_at(0));
}

static void test_the_texts(void) {
    char text[EFFECT_TEXT_ROOM];
    effect_param_knob_text(0.35f, text);
    CHECK(strtof(text, NULL) == 0.35f);
    effect_param_shown_text(param(steer(), "treble_shelf_db"), 6.0f, text);
    CHECK(strcmp(text, "6.00 dB") == 0);
    effect_param_shown_text(param(steer(), "wet"), 0.5f, text);
    CHECK(strcmp(text, "0.50") == 0);
}

int main(void) {
    RUN(test_what_is_offered);
    RUN(test_the_table_is_sound);
    RUN(test_a_parameter_by_its_key);
    RUN(test_the_range);
    RUN(test_the_slider);
    RUN(test_a_word_from_the_area);
    RUN(test_a_choice_from_the_area);
    RUN(test_the_kept_choice_read);
    RUN(test_a_damaged_kept_choice_is_none);
    RUN(test_the_kept_choice_written_and_read_back);
    RUN(test_what_the_server_starts_with);
    RUN(test_the_texts);
    return check_failures != 0;
}
