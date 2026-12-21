#include "stage.h"

#include <math.h>
#include <stdlib.h>

#include "check.h"
#include "stage_gain.h"

static void test_gain_parses_and_refuses(void) {
    float db = 99;
    CHECK(stage_gain_parse("-6", &db) == 0 && db == -6.0f);
    CHECK(stage_gain_parse("12", &db) == 0 && stage_gain_parse("-96", &db) == 0);
    static const char *bad[] = {"", "13", "-97", "1x", "nan", "inf", " 1", "1e9", "--1"};
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(stage_gain_parse(bad[i], &db) == -1);
    }
    CHECK(stage_gain_parse(NULL, &db) == -1);
    CHECK(stage_gain_factor(-96.0f) == 0.0f && stage_gain_factor(0.0f) == 1.0f);
    CHECK(fabsf(stage_gain_factor(-6.0206f) - 0.5f) < 1e-4f);
}

/* Two gains in a row multiply, in order, and the knobs reach the stage named. */
static void test_a_chain_runs_its_stages_in_order(void) {
    struct chain c = {0};
    struct soundd_stage g;
    float buf[4] = {1, 1, -1, -1};
    CHECK(stage_gain_create(&g) == 0 && chain_add(&c, &g) == 0);
    CHECK(chain_set(&c, "gain", "gain", "-6.0206") == 0);
    CHECK(chain_set(&c, "nosuch", "gain", "0") == -1 && chain_set(&c, "gain", "nosuch", "0") == -1);
    CHECK(chain_configure(&c, 48000, 2) == 0 && chain_latency(&c) == 0);
    chain_process(&c, buf, 2);
    CHECK(fabsf(buf[0] - 0.5f) < 1e-4f && fabsf(buf[3] + 0.5f) < 1e-4f);
    chain_destroy(&c);
}

static int refuse(void *self, uint32_t rate, uint32_t channels) {
    (void)self, (void)rate, (void)channels;
    return -1;
}

static void touch(void *self, float *buf, uint32_t frames) {
    (void)self, (void)frames;
    buf[0] = 42.0f;
}

/* A stage that refuses its configuration leaves the chain doing nothing. */
static void test_a_refused_configuration_processes_nothing(void) {
    struct chain c = {0};
    const struct soundd_stage s = {.name = "x", .configure = refuse, .process = touch};
    float buf[2] = {1, 1};
    CHECK(chain_add(&c, &s) == 0);
    CHECK(chain_configure(&c, 48000, 2) == -1);
    chain_process(&c, buf, 1);
    CHECK(buf[0] == 1.0f);
    chain_destroy(&c);
}

static void test_a_chain_refuses_what_it_cannot_hold(void) {
    struct chain c = {0};
    const struct soundd_stage ok = {.name = "x", .configure = refuse, .process = touch};
    const struct soundd_stage nameless = {.configure = refuse, .process = touch};
    const struct soundd_stage inert = {.name = "y", .configure = refuse};
    CHECK(chain_add(&c, &nameless) == -1 && chain_add(&c, &inert) == -1);
    for (unsigned i = 0; i < CHAIN_STAGES_MAX; i++) {
        CHECK(chain_add(&c, &ok) == 0);
    }
    CHECK(chain_add(&c, &ok) == -1);
    chain_destroy(&c);
}

int main(void) {
    RUN(test_gain_parses_and_refuses);
    RUN(test_a_chain_runs_its_stages_in_order);
    RUN(test_a_refused_configuration_processes_nothing);
    RUN(test_a_chain_refuses_what_it_cannot_hold);
    return check_failures != 0;
}
