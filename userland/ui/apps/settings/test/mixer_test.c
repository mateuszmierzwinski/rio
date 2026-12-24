/* The mixer over a streams area of its own making (mixer.h): what it reads
 * is checked, what it stores is what soundd reads. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mixer.h"

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static struct streams_area *area;

static void play(uint32_t slot, const char *name, uint32_t pid) {
    memset(area->slot[slot].name, 0, STREAMS_NAME_ROOM);
    memcpy(area->slot[slot].name, name, strlen(name) < STREAMS_NAME_ROOM ? strlen(name) : STREAMS_NAME_ROOM);
    area->slot[slot].pid = pid;
    atomic_store(&area->slot[slot].state, STREAM_PLAYING);
}

static void test_the_master_and_the_effect(void) {
    CHECK(!mixer_serving(area) && mixer_master(area) == 100u && mixer_effect(area) == 0u);
    atomic_store(&area->server, 7u);
    mixer_set_master(area, 40);
    CHECK(mixer_serving(area) && mixer_master(area) == 40u && atomic_load(&area->master) == 41u);
    mixer_set_master(area, 4000);
    CHECK(mixer_master(area) == 100u);
    mixer_set_effect(area, 2);
    CHECK(mixer_effect(area) == 2u && strcmp(streams_effect(atomic_load(&area->effect)), "matrix_steer") == 0);
    mixer_set_effect(area, STREAMS_EFFECTS); /* no such effect: not asked for */
    CHECK(mixer_effect(area) == 2u);
    atomic_store(&area->effect, 0xdeadbeefu); /* somebody's nonsense reads as none */
    CHECK(mixer_effect(area) == 0u);
}

static void test_the_programs_playing(void) {
    struct mixer_stream got[STREAMS_SLOTS];
    CHECK(mixer_streams(area, got, STREAMS_SLOTS) == 0);
    play(3, "mpv", 41);
    play(5, "", 42);
    play(9, "sixteen-chars-no", 43); /* fills the field: no NUL in it */
    play(11, "bad\x01\xffname", 44);
    atomic_store(&area->slot[12].state, STREAM_CLAIMED); /* not playing yet */
    CHECK(mixer_streams(area, got, STREAMS_SLOTS) == 4);
    CHECK(got[0].slot == 3 && strcmp(got[0].name, "mpv") == 0 && got[0].percent == 100u);
    CHECK(strcmp(got[1].name, "Program 42") == 0 && strcmp(got[2].name, "sixteen-chars-no") == 0);
    CHECK(strcmp(got[3].name, "bad??name") == 0);
    mixer_set_stream(area, 3, 25);
    mixer_set_stream(area, STREAMS_SLOTS, 25); /* no such slot: nothing */
    CHECK(mixer_streams(area, got, 2) == 2 && got[0].percent == 25u && atomic_load(&area->slot[3].volume) == 26u);
    atomic_store(&area->slot[3].volume, 0xffffffffu);
    CHECK(mixer_streams(area, got, 1) == 1 && got[0].percent == 100u);
    CHECK(mixer_streams(area, got, 0) == 0);
}

int main(void) {
    area = calloc(1, sizeof *area);
    test_the_master_and_the_effect();
    test_the_programs_playing();
    free(area);
    return failures != 0;
}
