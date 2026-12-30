/* label: the clock, a track's name from tags or its path, cuts, bands, dB. */
#include "label.h"

#include <string.h>

#include "check.h"

static bool clock_is(int64_t ms, const char *text) {
    char out[LABEL_CLOCK];
    label_clock(ms, out);
    return strcmp(out, text) == 0;
}

static void test_clock(void) {
    CHECK(clock_is(0, "0:00") && clock_is(999, "0:00") && clock_is(187000, "3:07") && clock_is(3599999, "59:59"));
    CHECK(clock_is(3600000, "1:00:00") && clock_is(3723000, "1:02:03"));
    CHECK(clock_is(-1, "--:--") && clock_is(INT64_MIN, "--:--"));
    CHECK(clock_is(INT64_MAX, "99:59:59"));
}

static bool title_is(const char *artist, const char *title, const char *path, const char *text) {
    char out[LABEL_TITLE];
    label_title(artist, title, path, out, sizeof out);
    return strcmp(out, text) == 0;
}

static void test_title(void) {
    CHECK(title_is("Niemen", "Dziwny jest ten \xc5\x9bwiat", "/m/a.mp3", "Niemen - Dziwny jest ten \xc5\x9bwiat"));
    CHECK(title_is(NULL, "Alone", "/m/a.mp3", "Alone") && title_is("", "Alone", "/m/a.mp3", "Alone"));
    CHECK(title_is("Artist", "", "/m/song one.flac", "song one.flac") && title_is(NULL, NULL, "plain.ogg", "plain.ogg"));
    CHECK(title_is(NULL, NULL, "/m/dir/", "/m/dir/") && title_is(NULL, NULL, NULL, "") && title_is(NULL, NULL, "", ""));
    CHECK(title_is("A\nB", "C\x1b[31m\x7f", NULL, "A?B - C?[31m?")); /* nothing a terminal or a list would act on */
}

static void test_title_is_cut_between_characters(void) {
    char out[8];
    label_title(NULL, "abcdef\xc5\x9bxyz", NULL, out, sizeof out); /* the two-byte letter would be cut in half */
    CHECK(strcmp(out, "abcdef") == 0);
    label_title(NULL, "abcde\xc5\x9bxyz", NULL, out, sizeof out);
    CHECK(strcmp(out, "abcde\xc5\x9b") == 0);
    label_title("x", "y", NULL, out, 1);
    CHECK(out[0] == '\0');
    out[0] = 'k';
    label_title("x", "y", NULL, out, 0); /* no room: not touched */
    CHECK(out[0] == 'k');
}

static void test_cut(void) {
    char out[LABEL_TITLE + 4u];
    label_cut("za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87", 6, out, sizeof out);
    CHECK(strcmp(out, "za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87") == 0); /* all of it: no dots */
    label_cut("za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87", 3, out, sizeof out);
    CHECK(strcmp(out, "za\xc5\xbc...") == 0);
    label_cut("abc", 0, out, sizeof out);
    CHECK(strcmp(out, "...") == 0);
    label_cut("", 5, out, sizeof out);
    CHECK(out[0] == '\0');
    label_cut("abcdef", 4, out, 4); /* too little room: still ended */
    CHECK(strcmp(out, "abc") == 0);
    CHECK(label_characters("za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87") == 6 && label_characters("") == 0);
}

static bool band_is(double hz, const char *text) {
    char out[LABEL_SHORT];
    label_band(hz, out);
    return strcmp(out, text) == 0;
}

static bool db_is(float db, const char *text) {
    char out[LABEL_SHORT];
    label_db(db, out);
    return strcmp(out, text) == 0;
}

static void test_band_and_db(void) {
    CHECK(band_is(31.25, "31") && band_is(62.5, "62") && band_is(500.0, "500") && band_is(1000.0, "1k") && band_is(16000.0, "16k"));
    CHECK(db_is(12.0f, "+12 dB") && db_is(0.0f, "0 dB") && db_is(-0.4f, "0 dB") && db_is(-3.2f, "-3 dB") && db_is(5.6f, "+6 dB"));
    CHECK(db_is(1e9f, "+99 dB") && db_is(-1e9f, "-99 dB"));
}

static void test_file_name(void) {
    CHECK(strcmp(label_file_name("/a/b/c.mp3"), "c.mp3") == 0 && strcmp(label_file_name("c.mp3"), "c.mp3") == 0);
    CHECK(strcmp(label_file_name("/a/b/"), "/a/b/") == 0 && strcmp(label_file_name(""), "") == 0);
}

int main(void) {
    test_clock();
    test_title();
    test_title_is_cut_between_characters();
    test_cut();
    test_band_and_db();
    test_file_name();
    return failures != 0;
}
