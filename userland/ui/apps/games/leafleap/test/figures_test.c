/* figures: frames gathered into a line a second with the camera's side, a second with no frame, no camera, time that runs backwards. */
#include "figures.h"

#include <string.h>

#include "check.h"

static const struct figures_camera on = {.on = true, .pictures_a_second = 30, .cost_us = 912};
static const struct figures_camera off = {.on = false, .pictures_a_second = 77, .cost_us = 77};

static void test_a_second_of_frames_is_one_line(void) {
    struct figures f = {0};
    char line[FIGURES_LINE] = "";
    for (uint32_t frame = 0; frame < 30u; frame++) {
        figures_frame(&f, 3000 + (int64_t)frame);
        CHECK(!figures_due(&f, 33000, &on, line));
    }
    CHECK(figures_due(&f, 10000, &on, line));
    CHECK(strcmp(line, "30 frames a second, 3014 us a frame drawn (slowest 3029); camera 30 pictures a second, 912 us a picture") == 0);
    CHECK(f.frames == 0 && f.since_us == 0 && f.slowest_us == 0); /* the next second begins anew */
}

static void test_a_second_with_no_frame_or_no_camera_says_so(void) {
    struct figures f = {0};
    char line[FIGURES_LINE] = "";
    CHECK(!figures_due(&f, FIGURES_EVERY_US - 1, &off, line) && line[0] == '\0');
    CHECK(figures_due(&f, 1, &off, line) && strcmp(line, "no frame drawn; no camera") == 0);
    figures_frame(&f, 500);
    CHECK(figures_due(&f, FIGURES_EVERY_US, &off, line) && strcmp(line, "1 frames a second, 500 us a frame drawn (slowest 500); no camera") == 0);
}

static void test_time_that_runs_backwards_counts_as_none(void) {
    struct figures f = {0};
    char line[FIGURES_LINE] = "";
    CHECK(!figures_due(&f, 600000, &on, line) && !figures_due(&f, -5000000, &on, line) && f.since_us == 600000);
    figures_frame(&f, -77);
    CHECK(f.drawing_us == 0 && f.slowest_us == 0 && f.frames == 1u);
    CHECK(figures_due(&f, INT64_MAX / 4, &on, line) && strstr(line, "0 frames a second") != NULL);
}

static void test_the_largest_numbers_fit_the_line(void) {
    const struct figures_camera busy = {.on = true, .pictures_a_second = UINT32_MAX, .cost_us = UINT32_MAX};
    struct figures f = {.frames = UINT32_MAX, .drawing_us = INT64_MAX, .slowest_us = INT64_MAX};
    char line[FIGURES_LINE + 8];
    memset(line, '#', sizeof line);
    CHECK(figures_due(&f, FIGURES_EVERY_US, &busy, line));
    CHECK(strlen(line) < FIGURES_LINE && line[FIGURES_LINE] == '#');
}

int main(void) {
    test_a_second_of_frames_is_one_line();
    test_a_second_with_no_frame_or_no_camera_says_so();
    test_time_that_runs_backwards_counts_as_none();
    test_the_largest_numbers_fit_the_line();
    return failures;
}
