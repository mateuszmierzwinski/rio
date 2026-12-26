#include "video.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

/* A picture waits for its time, is shown at it, and is thrown away only when
 * it is late and another one waits behind it. */
static void test_when_a_picture_is_due(void) {
    CHECK(video_due(100000000, 0, true) == VIDEO_WAIT);
    CHECK(video_due(100000000, 99000000, true) == VIDEO_SHOW); /* a millisecond early is its time */
    CHECK(video_due(100000000, 100000000, false) == VIDEO_SHOW);
    CHECK(video_due(100000000, 140000000, true) == VIDEO_SHOW); /* 40 ms late: still shown */
    CHECK(video_due(100000000, 160000000, true) == VIDEO_DROP);
    CHECK(video_due(100000000, 900000000, false) == VIDEO_SHOW); /* late, but all there is */
}

/* A decoder that falls behind the sound leaves out more the further it is. */
static void test_what_a_late_decoder_leaves_out(void) {
    CHECK(video_skip(-40000000) == VIDEO_SKIP_NONE); /* ahead */
    CHECK(video_skip(100000000) == VIDEO_SKIP_NONE);
    CHECK(video_skip(200000000) == VIDEO_SKIP_UNUSED);
    CHECK(video_skip(1500000000) == VIDEO_SKIP_UNUSED);
    CHECK(video_skip(1600000000) == VIDEO_SKIP_TO_WHOLE);
}

/* Pictures go in in the stream's order and their times come out in the
 * order they are shown. */
static void test_times_come_out_earliest_first(void) {
    struct video_times t = {.n = 0};
    int64_t pts = 0;
    CHECK(!video_times_take(&t, &pts));
    CHECK(video_times_put(&t, 0) && video_times_put(&t, 133) && video_times_put(&t, 66) && video_times_put(&t, 33));
    CHECK(video_times_take(&t, &pts) && pts == 0);
    CHECK(video_times_take(&t, &pts) && pts == 33);
    CHECK(video_times_put(&t, 100));
    CHECK(video_times_take(&t, &pts) && pts == 66);
    CHECK(video_times_take(&t, &pts) && pts == 100);
    CHECK(video_times_take(&t, &pts) && pts == 133);
    CHECK(!video_times_take(&t, &pts));
    for (uint32_t i = 0; i < VIDEO_TIMES; i++) {
        CHECK(video_times_put(&t, (int64_t)i));
    }
    CHECK(!video_times_put(&t, 7)); /* full */
}

static void test_the_file_is_read_two_seconds_ahead(void) {
    CHECK(video_may_read_on(0, 0));
    CHECK(video_may_read_on(1900000000, 0));
    CHECK(video_may_read_on(2000000000, 0));
    CHECK(!video_may_read_on(2100000000, 0));
    CHECK(video_may_read_on(2100000000, 200000000)); /* the clock moved on */
    CHECK(video_may_read_on(-5, 1000));              /* a packet behind the clock is read at once */
}

static void test_a_film_fits_its_window(void) {
    struct video_rect r = video_fit(1920, 1080, 1152, 700);
    CHECK(r.w == 1152 && r.h == 648 && r.x == 0 && r.y == 26);
    r = video_fit(1920, 1080, 1000, 300); /* a low window: the height decides */
    CHECK(r.h == 300 && r.w == 532 && r.x == 234 && r.y == 0);
    r = video_fit(640, 480, 101, 101);
    CHECK(r.w == 100 && r.h == 74 && r.w % 2 == 0 && r.h % 2 == 0);
    r = video_fit(0, 1080, 100, 100);
    CHECK(r.w == 0 && r.h == 0);
    r = video_fit(1920, 1080, 1, 100);
    CHECK(r.w == 0);
}

static void test_a_stage_is_summed(void) {
    struct video_stage s = {.name = "decode"};
    char line[160];
    CHECK(video_stage_average_ms(&s) == 0.0);
    video_stage_add(&s, 2000000), video_stage_add(&s, 4000000), video_stage_add(&s, 3000000);
    CHECK(s.n == 3 && s.worst_ns == 4000000 && video_stage_average_ms(&s) == 3.0);
    video_stage_line(&s, line, sizeof line);
    CHECK(strstr(line, "decode") != NULL && strstr(line, "3 times") != NULL && strstr(line, "4.00 ms") != NULL);
    video_stage_line(&s, line, 8); /* a short room: cut, not overrun */
    CHECK(strlen(line) == 7);
}

int main(void) {
    test_when_a_picture_is_due();
    test_what_a_late_decoder_leaves_out();
    test_times_come_out_earliest_first();
    test_the_file_is_read_two_seconds_ahead();
    test_a_film_fits_its_window();
    test_a_stage_is_summed();
    return failures != 0;
}
