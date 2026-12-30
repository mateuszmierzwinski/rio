/* fader: level and knob there and back, the wheel at its ends, the mute's memory, faders in a width, hostile names. */
#include "fader.h"

#include <limits.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
            failures++; \
        } \
    } while (0)

static void test_clamp(void) {
    CHECK(fader_clamp(0) == 0 && fader_clamp(37) == 37 && fader_clamp(100) == 100);
    CHECK(fader_clamp(101) == 100 && fader_clamp(UINT32_MAX) == 100 && fader_clamp(INT64_MAX) == 100);
    CHECK(fader_clamp(-1) == 0 && fader_clamp(INT64_MIN) == 0);
}

static void test_knob_stands_at_the_level(void) {
    struct fader_track t = {.top = 60, .height = 170};
    CHECK(fader_knob_y(t, 100) == 60 && fader_knob_y(t, 0) == 230 && fader_knob_y(t, 50) == 145);
    CHECK(fader_knob_y(t, 4000000000u) == 60); /* a level that is none stands at the top */
}

static void test_level_and_knob_there_and_back(void) {
    struct fader_track tall = {.top = 60, .height = 170}, exact = {.top = -20, .height = 100};
    for (uint32_t level = 0; level <= FADER_LEVEL_MAX; level++) {
        CHECK(fader_level_at(tall, fader_knob_y(tall, level)) == level);
        CHECK(fader_level_at(exact, fader_knob_y(exact, level)) == level);
    }
}

static void test_pointer_outside_the_track(void) {
    struct fader_track t = {.top = 60, .height = 170};
    CHECK(fader_level_at(t, 59) == 100 && fader_level_at(t, -5000) == 100 && fader_level_at(t, INT32_MIN) == 100);
    CHECK(fader_level_at(t, 231) == 0 && fader_level_at(t, 5000) == 0 && fader_level_at(t, INT32_MAX) == 0);
}

static void test_track_of_no_height(void) {
    struct fader_track flat = {.top = 10, .height = 0}, inverted = {.top = 10, .height = -40};
    CHECK(fader_knob_y(flat, 50) == 10 && fader_knob_y(inverted, 50) == 10);
    CHECK(fader_level_at(flat, 10) == 0 && fader_level_at(inverted, 0) == 0);
}

static void test_wheel(void) {
    CHECK(fader_wheel(50, true) == 55 && fader_wheel(50, false) == 45);
    CHECK(fader_wheel(98, true) == 100 && fader_wheel(100, true) == 100);
    CHECK(fader_wheel(3, false) == 0 && fader_wheel(0, false) == 0);
    CHECK(fader_wheel(UINT32_MAX, false) == 95 && fader_wheel(UINT32_MAX, true) == 100);
}

static void test_mute_keeps_the_level(void) {
    struct fader_mute m = {0};
    CHECK(fader_mute_toggle(&m, 70) == 0 && m.muted && m.kept == 70);
    fader_mute_follow(&m, 0); /* the 0 it stored itself, seen again */
    CHECK(m.muted);
    CHECK(fader_mute_toggle(&m, 0) == 70 && !m.muted);
}

static void test_mute_ends_when_the_level_is_raised(void) {
    struct fader_mute m = {0};
    (void)fader_mute_toggle(&m, 70);
    fader_mute_follow(&m, 30); /* raised in System Settings */
    CHECK(!m.muted);
    CHECK(fader_mute_toggle(&m, 30) == 0 && m.muted && m.kept == 30); /* the next press mutes again, from the new level */
}

static void test_mute_at_nothing_and_of_garbage(void) {
    struct fader_mute m = {0};
    CHECK(fader_mute_toggle(&m, 0) == 0 && m.muted);
    CHECK(fader_mute_toggle(&m, 0) == 0 && !m.muted); /* it was silent before: it is silent after */
    CHECK(fader_mute_toggle(&m, 4000000000u) == 0 && m.kept == 100);
    m.kept = 4000000000u; /* a memory that is no level */
    CHECK(fader_mute_toggle(&m, 0) == 100);
}

static void test_no_fader_and_one(void) {
    struct fader_layout none = fader_lay_out(0, 480), one = fader_lay_out(1, 480);
    CHECK(none.shown == 0 && none.hidden == 0 && none.pitch == 0);
    CHECK(one.shown == 1 && one.hidden == 0 && one.pitch == FADER_PITCH_MAX); /* one fader does not take the whole width */
}

static void test_many_faders_share_the_width(void) {
    struct fader_layout six = fader_lay_out(6, 480), eight = fader_lay_out(8, 480);
    CHECK(six.shown == 6 && six.hidden == 0 && six.pitch == 80);
    CHECK(eight.shown == 8 && eight.hidden == 0 && eight.pitch == 60);
    CHECK(eight.pitch * (int32_t)eight.shown <= 480);
}

static void test_more_faders_than_fit(void) {
    struct fader_layout l = fader_lay_out(16, 480);
    CHECK(l.shown == 8 && l.hidden == 8 && l.pitch == FADER_PITCH_MIN);
    l = fader_lay_out(UINT32_MAX, 480);
    CHECK(l.shown == 8 && l.hidden == UINT32_MAX - 8u);
}

static void test_no_width_for_a_fader(void) {
    struct fader_layout narrow = fader_lay_out(3, FADER_PITCH_MIN - 1), none = fader_lay_out(3, 0), less = fader_lay_out(3, -200);
    CHECK(narrow.shown == 0 && narrow.hidden == 3 && narrow.pitch == 0);
    CHECK(none.shown == 0 && none.hidden == 3 && less.shown == 0 && less.hidden == 3);
    CHECK(fader_lay_out(3, FADER_PITCH_MIN).shown == 1);
}

static void test_label_that_fits(void) {
    char out[FADER_LABEL_ROOM];
    fader_label("mpv", 16, out);
    CHECK(strcmp(out, "mpv") == 0);
    fader_label("firefox", 7, out);
    CHECK(strcmp(out, "firefox") == 0);
}

static void test_label_cut(void) {
    char out[FADER_LABEL_ROOM];
    fader_label("USB sound device (041e:3232)", 12, out);
    CHECK(strcmp(out, "USB sound...") == 0);
    fader_label("librespot", 3, out); /* no room for the dots */
    CHECK(strcmp(out, "lib") == 0);
    fader_label("librespot", 0, out);
    CHECK(strcmp(out, "") == 0);
}

static void test_label_of_nothing(void) {
    char out[FADER_LABEL_ROOM] = "left over";
    fader_label(NULL, 10, out);
    CHECK(strcmp(out, "") == 0);
    fader_label("", 10, out);
    CHECK(strcmp(out, "") == 0);
}

static void test_label_overlong(void) {
    char name[4096], out[FADER_LABEL_ROOM + 8];
    memset(name, 'a', sizeof name - 1u);
    name[sizeof name - 1u] = '\0';
    memset(out, 'Z', sizeof out);
    fader_label(name, UINT32_MAX, out);
    CHECK(strlen(out) == FADER_LABEL_ROOM - 1u && strcmp(out + FADER_LABEL_ROOM - 4u, "...") == 0);
    CHECK(out[FADER_LABEL_ROOM] == 'Z'); /* nothing past the label's room */
}

static void test_label_control_characters(void) {
    char out[FADER_LABEL_ROOM];
    fader_label("a\nb\tc\x1b[31m\x7f", 32, out);
    CHECK(strcmp(out, "a?b?c?[31m?") == 0);
}

static void test_label_never_cuts_a_character(void) {
    char out[FADER_LABEL_ROOM];
    fader_label("Gda\xc5\x84sk radio", 7, out); /* 7 - 3 = 4 bytes would end inside the n with an acute */
    CHECK(strcmp(out, "Gda...") == 0);
    fader_label("\xc5\x84\xc5\x84", 3, out);
    CHECK(strcmp(out, "\xc5\x84") == 0);
    fader_label("\x80\x80\x80\x80\x80\x80", 5, out); /* bytes that are no character: none is kept in part */
    CHECK(strcmp(out, "...") == 0);
}

int main(void) {
    test_clamp();
    test_knob_stands_at_the_level();
    test_level_and_knob_there_and_back();
    test_pointer_outside_the_track();
    test_track_of_no_height();
    test_wheel();
    test_mute_keeps_the_level();
    test_mute_ends_when_the_level_is_raised();
    test_mute_at_nothing_and_of_garbage();
    test_no_fader_and_one();
    test_many_faders_share_the_width();
    test_more_faders_than_fit();
    test_no_width_for_a_fader();
    test_label_that_fits();
    test_label_cut();
    test_label_of_nothing();
    test_label_overlong();
    test_label_control_characters();
    test_label_never_cuts_a_character();
    if (failures != 0) {
        fprintf(stderr, "fader_test: %d failed\n", failures);
        return 1;
    }
    printf("fader_test: ok\n");
    return 0;
}
