/* figures: frames gathered into a line a second, a second with no frame, time that runs backwards. */
#include "figures.h"

#include <string.h>

#include "check.h"

static void test_a_second_of_frames_is_one_line(void) {
    struct figures f = {0};
    char line[FIGURES_LINE] = "";
    for (uint32_t frame = 0; frame < 30u; frame++) {
        figures_frame(&f, 200u + frame, 3000 + (int64_t)frame);
        CHECK(!figures_due(&f, 33000, line) || frame == 30u);
    }
    CHECK(figures_due(&f, 10000, line));
    CHECK(strstr(line, "30 frames a second") != NULL && strstr(line, "214 operations a frame (most 229)") != NULL);
    CHECK(strstr(line, "3014 us a frame drawn (slowest 3029)") != NULL);
    CHECK(f.frames == 0 && f.since_us == 0 && f.most == 0); /* the next second begins anew */
}

static void test_a_second_with_no_frame_says_so(void) {
    struct figures f = {0};
    char line[FIGURES_LINE] = "";
    CHECK(!figures_due(&f, FIGURES_EVERY_US - 1, line) && line[0] == '\0');
    CHECK(figures_due(&f, 1, line) && strcmp(line, "no frame drawn") == 0);
}

static void test_time_that_runs_backwards_counts_as_none(void) {
    struct figures f = {0};
    char line[FIGURES_LINE] = "";
    CHECK(!figures_due(&f, 600000, line) && !figures_due(&f, -5000000, line) && f.since_us == 600000);
    figures_frame(&f, 10, -77);
    CHECK(f.drawing_us == 0 && f.slowest_us == 0 && f.frames == 1u);
    CHECK(figures_due(&f, INT64_MAX / 4, line) && strstr(line, "0 frames a second") != NULL);
}

int main(void) {
    test_a_second_of_frames_is_one_line();
    test_a_second_with_no_frame_says_so();
    test_time_that_runs_backwards_counts_as_none();
    return failures;
}
