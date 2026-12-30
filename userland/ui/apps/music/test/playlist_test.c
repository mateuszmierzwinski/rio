/* playlist: the list and its current entry, next and previous with repeat
 * and shuffle, and .m3u files there and back, hostile ones too. */
#include "playlist.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"

static struct playlist p, q;

static void fill(struct playlist *list, uint32_t n, uint32_t seed) {
    char path[32];
    playlist_clear(list);
    playlist_init(list, seed);
    for (uint32_t i = 0; i < n; i++) {
        snprintf(path, sizeof path, "/music/%u.mp3", i);
        CHECK(playlist_add(list, path));
    }
}

static bool is(const struct playlist *list, uint32_t index, const char *path) {
    return index < list->count && strcmp(list->entry[index].path, path) == 0;
}

static void test_add_and_refuse(void) {
    static char longest[PLAYLIST_PATH + 8u];
    fill(&p, 0, 1);
    CHECK(p.count == 0 && p.current == PLAYLIST_NONE);
    CHECK(!playlist_add(&p, NULL) && !playlist_add(&p, ""));
    memset(longest, 'a', PLAYLIST_PATH);
    CHECK(!playlist_add(&p, longest)); /* one byte too long */
    longest[PLAYLIST_PATH - 1u] = '\0';
    CHECK(playlist_add(&p, longest) && p.count == 1);
    CHECK(playlist_add(&p, "../up/and/away.ogg") && is(&p, 1, "../up/and/away.ogg")); /* kept as given */
    CHECK(p.entry[1].duration_ms == PLAYLIST_UNMEASURED);
}

static void test_the_bound(void) {
    fill(&p, PLAYLIST_MAX, 1);
    CHECK(p.count == PLAYLIST_MAX && !playlist_add(&p, "/one/too/many.mp3"));
    CHECK(playlist_remove(&p, 0) && playlist_add(&p, "/now/it/fits.mp3") && is(&p, PLAYLIST_MAX - 1u, "/now/it/fits.mp3"));
}

static void test_remove_keeps_the_current(void) {
    fill(&p, 5, 1);
    CHECK(playlist_set_current(&p, 2) && !playlist_set_current(&p, 5));
    CHECK(playlist_remove(&p, 0) && p.current == 1 && is(&p, 1, "/music/2.mp3"));
    CHECK(playlist_remove(&p, 3) && p.current == 1 && p.count == 3);
    CHECK(playlist_remove(&p, 1) && p.current == PLAYLIST_NONE && p.count == 2);
    CHECK(!playlist_remove(&p, 2));
    CHECK(playlist_next(&p) == 0); /* none current: the first */
}

static void test_move(void) {
    fill(&p, 5, 1);
    CHECK(playlist_set_current(&p, 1));
    CHECK(playlist_move(&p, 1, 3) && is(&p, 3, "/music/1.mp3") && is(&p, 1, "/music/2.mp3") && p.current == 3);
    CHECK(playlist_move(&p, 4, 0) && is(&p, 0, "/music/4.mp3") && is(&p, 4, "/music/1.mp3") && p.current == 4);
    CHECK(playlist_move(&p, 2, 2) && p.current == 4);
    CHECK(!playlist_move(&p, 5, 0) && !playlist_move(&p, 0, 5));
}

static void test_in_order(void) {
    fill(&p, 3, 1);
    CHECK(playlist_previous(&p) == PLAYLIST_NONE);
    CHECK(playlist_next(&p) == 0 && playlist_next(&p) == 1 && playlist_next(&p) == 2);
    CHECK(playlist_next(&p) == PLAYLIST_NONE && p.current == 2); /* the end: it stays */
    CHECK(playlist_previous(&p) == 1 && playlist_previous(&p) == 0 && playlist_previous(&p) == 0);
    p.repeat = true;
    CHECK(playlist_previous(&p) == 2 && playlist_next(&p) == 0);
    fill(&p, 0, 1);
    CHECK(playlist_next(&p) == PLAYLIST_NONE && playlist_previous(&p) == PLAYLIST_NONE);
}

/* Plays `rounds` rounds of a shuffled list of n, checking that each round visits every entry once. */
static void every_entry_once_a_round(struct playlist *list, uint32_t n, uint32_t rounds) {
    static uint8_t seen[PLAYLIST_MAX];
    for (uint32_t r = 0; r < rounds; r++) {
        memset(seen, 0, sizeof seen);
        for (uint32_t i = 0; i < n; i++) {
            int32_t at = r == 0 && i == 0 && list->current != PLAYLIST_NONE ? list->current : playlist_next(list);
            CHECK(at >= 0 && (uint32_t)at < n && seen[at]++ == 0);
        }
    }
}

static void test_shuffle_visits_every_entry_once(void) {
    fill(&p, 17, 42);
    playlist_set_shuffle(&p, true);
    every_entry_once_a_round(&p, 17, 1);
    CHECK(playlist_next(&p) == PLAYLIST_NONE); /* through, and not repeating */
    fill(&p, 17, 42);
    p.repeat = true;
    playlist_set_current(&p, 5);
    playlist_set_shuffle(&p, true);
    CHECK(p.current == 5 && p.order[0] == 5); /* the one playing has the first turn */
    every_entry_once_a_round(&p, 17, 4);
}

static void test_shuffle_is_the_seeds(void) {
    fill(&p, 50, 7), fill(&q, 50, 7);
    playlist_set_shuffle(&p, true), playlist_set_shuffle(&q, true);
    for (uint32_t i = 0; i < 50; i++) {
        CHECK(playlist_next(&p) == playlist_next(&q));
    }
    fill(&q, 50, 8);
    playlist_set_shuffle(&q, true);
    CHECK(memcmp(p.order, q.order, 50 * sizeof p.order[0]) != 0); /* another seed, another order */
    playlist_clear(&q);
    playlist_init(&q, 0); /* seed 0 is taken as 1: the generator never sticks */
    CHECK(q.random == 1u);
}

static void test_shuffle_through_changes(void) {
    static uint8_t seen[32];
    fill(&p, 10, 3);
    playlist_set_shuffle(&p, true);
    for (uint32_t i = 0; i < 4; i++) {
        seen[playlist_next(&p)]++;
    }
    CHECK(playlist_add(&p, "/music/10.mp3")); /* still to come in this round */
    CHECK(playlist_previous(&p) >= 0 && playlist_next(&p) >= 0); /* back one and on again: where it was */
    for (int32_t at = playlist_next(&p); at != PLAYLIST_NONE; at = playlist_next(&p)) {
        seen[at]++;
    }
    for (uint32_t i = 0; i < 11; i++) {
        CHECK(seen[i] == 1);
    }
    fill(&p, 6, 3);
    playlist_set_shuffle(&p, true);
    CHECK(playlist_next(&p) >= 0);
    CHECK(playlist_remove(&p, (uint32_t)p.order[3]) && p.count == 5);
    for (uint32_t t = 0; t < 5; t++) {
        CHECK(p.order[t] < 5);
    }
    CHECK(p.order[p.turn] == p.current);
    CHECK(playlist_move(&p, 0, 4) && p.order[p.turn] == p.current);
}

static void test_durations(void) {
    fill(&p, 3, 1);
    CHECK(playlist_add(&p, "/music/1.mp3")); /* the same file twice */
    CHECK(playlist_first_unmeasured(&p) == 0);
    playlist_set_duration(&p, "/music/0.mp3", 61000);
    playlist_set_duration(&p, "/music/1.mp3", PLAYLIST_UNREADABLE);
    CHECK(p.entry[0].duration_ms == 61000 && p.entry[3].duration_ms == PLAYLIST_UNREADABLE);
    CHECK(playlist_first_unmeasured(&p) == 2);
    playlist_set_duration(&p, "/music/2.mp3", 1);
    playlist_set_duration(&p, "/nobody", 1);
    CHECK(playlist_first_unmeasured(&p) == PLAYLIST_NONE);
}

static uint32_t parse(const char *text, size_t n, const char *dir) {
    fill(&p, 0, 1);
    return playlist_parse_m3u(&p, text, n, dir);
}

static void test_m3u_read(void) {
    static const char file[] = "\xef\xbb\xbf#EXTM3U\r\n#EXTINF:123,Somebody - Something\r\none.mp3\r\n\r\n  /abs/two.flac \t\r\n"
                               "../other/three.ogg\nsub dir/four.wav";
    CHECK(parse(file, sizeof file - 1u, "/home/lists") == 4);
    CHECK(is(&p, 0, "/home/lists/one.mp3") && is(&p, 1, "/abs/two.flac"));
    CHECK(is(&p, 2, "/home/lists/../other/three.ogg") && is(&p, 3, "/home/lists/sub dir/four.wav"));
    CHECK(parse(file, sizeof file - 1u, NULL) == 4 && is(&p, 0, "one.mp3"));
    CHECK(parse(file, sizeof file - 1u, "") == 4 && is(&p, 2, "../other/three.ogg"));
}

static void test_m3u_hostile(void) {
    static char big[(1u << 20) + 64u];
    static const char nul[] = "a.mp3\nb\0c.mp3\nd.mp3\n";
    size_t n;
    CHECK(parse("", 0, "/d") == 0 && parse(NULL, 0, "/d") == 0 && parse(NULL, 99, "/d") == 0);
    CHECK(parse("\n\r\n\n   \n#\n", 10, "/d") == 0);
    CHECK(parse(nul, sizeof nul - 1u, "/d") == 2 && is(&p, 0, "/d/a.mp3") && is(&p, 1, "/d/d.mp3")); /* the line with a NUL is no path */
    memset(big, 'x', 1u << 20);
    n = (1u << 20) + (size_t)snprintf(big + (1u << 20), 64, "\nafter.mp3");
    CHECK(parse(big, n, "/d") == 1 && is(&p, 0, "/d/after.mp3")); /* a megabyte's line is left out, the next is read */
    CHECK(parse(big, 1u << 20, "/d") == 0);                          /* and with no end at all */
    CHECK(parse("\xff\xfe\x80garbage\x01\n", 12, "/d") == 1);        /* bytes that are no text are still a name */
}

static void test_m3u_fills_the_list_and_stops(void) {
    static char many[PLAYLIST_MAX * 8u + 64u];
    size_t n = 0;
    for (uint32_t i = 0; i < PLAYLIST_MAX + 5u; i++) {
        n += (size_t)snprintf(many + n, sizeof many - n, "%u.mp3\n", i % 1000u);
    }
    CHECK(parse(many, n, "/d") == PLAYLIST_MAX && p.count == PLAYLIST_MAX);
    CHECK(playlist_parse_m3u(&p, many, n, "/d") == 0);
}

static void test_resolve(void) {
    static char dir[PLAYLIST_PATH];
    char out[PLAYLIST_PATH];
    CHECK(playlist_resolve("/a", "b.mp3", out) && strcmp(out, "/a/b.mp3") == 0);
    CHECK(playlist_resolve("/a", "/b.mp3", out) && strcmp(out, "/b.mp3") == 0);
    memset(dir, 'd', PLAYLIST_PATH - 6u);
    CHECK(playlist_resolve(dir, "b.mp", out));    /* 1018 + 1 + 4: the longest that fits */
    CHECK(!playlist_resolve(dir, "b.mp3", out));  /* one more does not */
}

static void test_m3u_write(void) {
    char text[128], tight[10];
    fill(&p, 2, 1);
    CHECK(playlist_add(&p, "/with\nnewline.mp3") && playlist_add(&p, "#not-a-comment.mp3"));
    CHECK(playlist_write_m3u(&p, text, sizeof text) == 26); /* the two that would not read back are left out */
    CHECK(strcmp(text, "/music/0.mp3\n/music/1.mp3\n") == 0);
    CHECK(playlist_write_m3u(&p, tight, sizeof tight) == 26 && strcmp(tight, "/music/0.") == 0);
    CHECK(playlist_write_m3u(&p, NULL, 0) == 26);
    CHECK(parse(text, strlen(text), NULL) == 2 && is(&p, 1, "/music/1.mp3")); /* and back */
    fill(&p, 0, 1);
    CHECK(playlist_write_m3u(&p, text, sizeof text) == 0 && text[0] == '\0');
}

int main(void) {
    test_add_and_refuse();
    test_the_bound();
    test_remove_keeps_the_current();
    test_move();
    test_in_order();
    test_shuffle_visits_every_entry_once();
    test_shuffle_is_the_seeds();
    test_shuffle_through_changes();
    test_durations();
    test_m3u_read();
    test_m3u_hostile();
    test_m3u_fills_the_list_and_stops();
    test_resolve();
    test_m3u_write();
    playlist_clear(&p), playlist_clear(&q);
    return failures != 0;
}
