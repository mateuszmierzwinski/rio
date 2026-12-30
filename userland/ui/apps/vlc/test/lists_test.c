/* lists_test — what rio-vlc's menus list: the speeds, and a film's tracks. */
#include "speed.h"
#include "tracks.h"

#include <string.h>

#include "check.h"

static void test_the_speeds(void) {
    static const float rates[SPEEDS] = {0.25f, 0.5f, 0.75f, 1.0f, 1.25f, 1.5f, 2.0f};
    for (uint32_t i = 0; i < SPEEDS; i++) {
        CHECK(speed_rate(i) == rates[i] && speed_label(i)[0] != '\0');
    }
    CHECK(speed_rate(SPEED_NORMAL) == 1.0f && strcmp(speed_label(0), "0.25x") == 0 && strcmp(speed_label(6), "2x") == 0);
    CHECK(speed_rate(SPEEDS) == 1.0f && speed_label(SPEEDS)[0] == '\0'); /* a speed that is none: the film's own, no name */
}

static void test_tracks_are_kept(void) {
    struct tracks t;
    tracks_clear(&t);
    CHECK(t.count == 0 && tracks_id_at(&t, 0) == TRACKS_NONE);
    CHECK(tracks_add(&t, -1, "Disable") && tracks_add(&t, 2, "Track 1 - [English]") && tracks_add(&t, 3, NULL));
    CHECK(tracks_add(&t, 4, ""));
    CHECK(t.count == 4 && tracks_id_at(&t, 0) == -1 && tracks_id_at(&t, 1) == 2 && tracks_id_at(&t, 4) == TRACKS_NONE);
    CHECK(strcmp(t.name[1], "Track 1 - [English]") == 0);
    CHECK(strcmp(t.name[2], "Track 3") == 0 && strcmp(t.name[3], "Track 4") == 0); /* no description: its number */
}

static void test_too_many_and_too_long(void) {
    struct tracks t;
    char longest[200];
    memset(longest, 'a', sizeof longest - 1);
    longest[sizeof longest - 1] = '\0';
    tracks_clear(&t);
    for (uint32_t i = 0; i < TRACKS_MAX; i++) {
        CHECK(tracks_add(&t, (int32_t)i, longest));
    }
    CHECK(!tracks_add(&t, 99, "one too many") && t.count == TRACKS_MAX);
    CHECK(strlen(t.name[0]) == TRACKS_NAME - 1u); /* cut, not overrun */
    CHECK(tracks_id_at(&t, TRACKS_MAX - 1u) == (int32_t)TRACKS_MAX - 1 && tracks_id_at(&t, TRACKS_MAX) == TRACKS_NONE);
}

int main(void) {
    test_the_speeds();
    test_tracks_are_kept();
    test_too_many_and_too_long();
    return failures != 0;
}
