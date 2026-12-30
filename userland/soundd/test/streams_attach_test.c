/* soundd's following of the area's effect word and parameter words
 * (streams_attach.h), over an area of the test's own making: what a mixer
 * stores is acted on once, in the order that keeps a new effect and its
 * values together, and nonsense is put back. */
#include "streams_attach.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "effect_params.h"

static struct streams_server server;
static char asked[32];
static const char *played; /* what the server answers it plays; NULL: what was asked */
static int effects, with_values, params;

static const char *effect_asked(void *ctx, const char *algorithm, bool values) {
    (void)ctx;
    snprintf(asked, sizeof asked, "%s", algorithm);
    effects++;
    with_values += values ? 1 : 0;
    return played != NULL ? played : algorithm;
}

static void params_changed(void *ctx) {
    (void)ctx;
    params++;
}

static void fresh(void) {
    memset(server.area, 0, sizeof *server.area);
    server.effect = effect_asked, server.params = params_changed;
    server.effect_seen = server.params_seen = server.params_rest = 0;
    effects = with_values = params = 0, played = NULL;
    streams_say_effect(&server, "none");
}

static void follow_for(uint32_t periods) {
    for (uint32_t i = 0; i < periods; i++) {
        streams_follow(&server);
    }
}

static void test_nothing_stored_nothing_asked(void) {
    fresh();
    CHECK(atomic_load(&server.area->effect) == 1u && atomic_load(&server.area->effect_params_for) == 1u);
    follow_for(3u * STREAMS_PARAMS_EVERY);
    CHECK(effects == 0 && params == 0);
}

/* A mixer that knows nothing of parameters (built before E3.10). */
static void test_an_effect_alone_starts_at_its_defaults(void) {
    fresh();
    atomic_store(&server.area->effect, 3u);
    follow_for(2);
    CHECK(effects == 1 && with_values == 0 && strcmp(asked, "matrix_steer") == 0);
    CHECK(atomic_load(&server.area->effect_params_for) == 3u); /* the words are that effect's from now */
}

static void test_an_effect_with_its_values(void) {
    fresh();
    atomic_store(&server.area->effect_params_for, 7u);
    atomic_store(&server.area->effect_param[0], effect_param_word(0.6f));
    atomic_fetch_add(&server.area->effect_params_serial, 1u);
    follow_for(STREAMS_PARAMS_EVERY); /* the effect word is not there yet: values for another effect are passed over */
    CHECK(effects == 0 && params == 0);
    atomic_store(&server.area->effect, 7u);
    follow_for(STREAMS_PARAMS_EVERY);
    CHECK(effects == 1 && with_values == 1 && params == 0 && strcmp(asked, "spectralx") == 0);
}

static void test_changed_values_now_and_then(void) {
    fresh();
    for (uint32_t step = 0; step < 3u * STREAMS_PARAMS_EVERY; step++) { /* a drag: a value at every period */
        atomic_store(&server.area->effect_param[0], effect_param_word(0.01f * (float)step));
        atomic_fetch_add(&server.area->effect_params_serial, 1u);
        streams_follow(&server);
    }
    CHECK(params == 3 && effects == 0);
    follow_for(3u * STREAMS_PARAMS_EVERY); /* nothing more was stored */
    CHECK(params == 3);
}

static void test_nonsense_is_put_back(void) {
    fresh();
    atomic_store(&server.area->effect, 0xdeadbeefu);
    follow_for(1);
    CHECK(effects == 0 && atomic_load(&server.area->effect) == 1u);
    atomic_store(&server.area->effect_params_for, 0xdeadbeefu); /* values for no effect there is */
    atomic_fetch_add(&server.area->effect_params_serial, 1u);
    follow_for(STREAMS_PARAMS_EVERY);
    CHECK(params == 0);
}

/* The server plays another effect than was asked for (deep_field is no
 * longer offered: none): the area says what plays. */
static void test_another_effect_played_is_said(void) {
    fresh();
    played = "none";
    atomic_store(&server.area->effect, 6u);
    follow_for(1);
    CHECK(effects == 1 && strcmp(asked, "deep_field") == 0);
    CHECK(atomic_load(&server.area->effect) == 1u && atomic_load(&server.area->effect_params_for) == 1u);
    follow_for(2);
    CHECK(effects == 1); /* its own saying is not a new wish */
}

static void test_the_words_read_and_said(void) {
    uint32_t read[STREAMS_EFFECT_PARAMS], say[STREAMS_EFFECT_PARAMS] = {0};
    fresh();
    atomic_store(&server.area->effect_param[1], 0xffffffffu);
    streams_read_params(&server, read);
    CHECK(read[0] == 0u && read[1] == 0xffffffffu);
    say[0] = effect_param_word(1.0f), say[1] = effect_param_word(0.3f);
    atomic_store(&server.area->effect_param[0], effect_param_word(0.7f)); /* a mixer's newer wish, after the read */
    streams_say_params(&server, read, say);
    CHECK(atomic_load(&server.area->effect_param[0]) == effect_param_word(0.7f)); /* left for the next look */
    CHECK(atomic_load(&server.area->effect_param[1]) == effect_param_word(0.3f)); /* the nonsense corrected */
}

int main(void) {
    server.area = calloc(1, sizeof *server.area);
    RUN(test_nothing_stored_nothing_asked);
    RUN(test_an_effect_alone_starts_at_its_defaults);
    RUN(test_an_effect_with_its_values);
    RUN(test_changed_values_now_and_then);
    RUN(test_nonsense_is_put_back);
    RUN(test_another_effect_played_is_said);
    RUN(test_the_words_read_and_said);
    free(server.area);
    return check_failures != 0;
}
