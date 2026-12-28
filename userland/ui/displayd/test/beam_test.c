#include "beam.h"

#include "check.h"

/* 720p at 60: 750 lines of 22.2 us; the vsync as the blank begins, row 0 thirty lines later. */
static const struct beam b = {.vsync_us = 1000000u, .refresh_mhz = 60000u, .height = 720};

static void test_the_row_follows_the_clock(void) {
    CHECK(beam_row(&b, 1000000u) == -30);
    CHECK(beam_row(&b, 1000000u + 667u) == 0 || beam_row(&b, 1000000u + 667u) == -1);
    CHECK(beam_row(&b, 1000000u + 8333u) >= 343 && beam_row(&b, 1000000u + 8333u) <= 346);
    CHECK(beam_row(&b, 1000000u + 16666u + 8333u) >= 343 && beam_row(&b, 1000000u + 16666u + 8333u) <= 346); /* frame after frame */
}

static void test_a_beam_that_is_not_known_asks_no_wait(void) {
    struct beam none = {0};
    struct beam stale = b;
    CHECK(beam_row(&none, 5u) == INT32_MIN && beam_wait_us(&none, 5u, 0, 720) == 0);
    CHECK(beam_wait_us(&stale, 1000000u + 6000000u, 100, 400) == 0); /* six seconds old */
    CHECK(beam_wait_us(&b, 999999u, 100, 400) == 0);                 /* before it */
}

static void test_rows_are_copied_ahead_of_the_beam_or_behind_it(void) {
    uint64_t at_344 = 1000000u + 8333u;
    CHECK(beam_wait_us(&b, at_344, 400, 200) == 0); /* the beam is well above: the copy keeps ahead */
    CHECK(beam_wait_us(&b, at_344, 0, 300) == 0);   /* it is past them */
    CHECK(beam_wait_us(&b, at_344, 100, 400) > 0);  /* inside: until it is past row 506 */
    CHECK(beam_wait_us(&b, at_344, 100, 400) >= 3500u && beam_wait_us(&b, at_344, 100, 400) <= 3700u);
    CHECK(beam_wait_us(&b, at_344, 360, 100) > 0);  /* about to enter: within the margin */
    CHECK(beam_wait_us(&b, at_344, 0, 720) >= 8300u && beam_wait_us(&b, at_344, 0, 720) <= 8400u); /* all of it: the blank */
    CHECK(beam_wait_us(&b, 1000000u, 0, 720) == 0); /* the blank has begun: now */
    CHECK(beam_wait_us(&b, 1000000u + 16000u, 0, 720) >= 600u && beam_wait_us(&b, 1000000u + 16000u, 0, 720) <= 720u); /* thirty rows left */
}

int main(void) {
    RUN(test_the_row_follows_the_clock);
    RUN(test_a_beam_that_is_not_known_asks_no_wait);
    RUN(test_rows_are_copied_ahead_of_the_beam_or_behind_it);
    return check_failures != 0;
}
