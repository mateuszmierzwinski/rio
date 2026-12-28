#include "text.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "check.h"

static uint8_t *ttf;
static size_t ttf_bytes;
static struct canvas_font font;

static void load_the_go_font(void) {
    FILE *f = fopen("third_party/fonts/go/Go-Regular.ttf", "rb");
    if (f == NULL) {
        return;
    }
    fseek(f, 0, SEEK_END);
    ttf_bytes = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    ttf = malloc(ttf_bytes);
    ttf_bytes = fread(ttf, 1, ttf_bytes, f);
    fclose(f);
}

static uint32_t next_of(const char *s, size_t n, size_t *taken) {
    const char *p = s;
    size_t left = n;
    uint32_t cp = canvas_utf8_next(&p, &left);
    *taken = (size_t)(p - s);
    return cp;
}

static void test_utf8_decodes_what_is_valid(void) {
    size_t t;
    CHECK(next_of("A", 1, &t) == 'A' && t == 1);
    CHECK(next_of("\xc3\xa9", 2, &t) == 0xe9u && t == 2);
    CHECK(next_of("\xe2\x82\xac", 3, &t) == 0x20acu && t == 3);
    CHECK(next_of("\xf0\x9f\x98\x80", 4, &t) == 0x1f600u && t == 4);
    CHECK(next_of("", 0, &t) == 0);
}

/* Each bad sequence is one U+FFFD and one byte, never a read past the end. */
static void test_utf8_refuses_what_is_not(void) {
    static const struct { const char *s; size_t n; } bad[] = {
        {"\x80", 1}, {"\xc0\xaf", 2}, {"\xe0\x80\xaf", 3}, {"\xed\xa0\x80", 3}, {"\xf4\x90\x80\x80", 4},
        {"\xe2\x82", 2}, {"\xff", 1}, {"\xc3", 1}, {"\xf0\x9f\x98", 3}, {"\xc3\x28", 2},
    };
    size_t t;
    for (unsigned i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(next_of(bad[i].s, bad[i].n, &t) == 0xfffdu && t == 1);
    }
}

static void test_fonts_load_or_refuse(void) {
    struct canvas_font f;
    static const uint8_t junk[64] = {1, 2, 3};
    CHECK(ttf != NULL && canvas_font_load(&font, ttf, ttf_bytes) == 0);
    CHECK(canvas_font_load(&f, NULL, 100) == -1 && canvas_font_load(&f, junk, sizeof junk) == -1);
    CHECK(canvas_font_load(&f, junk, 4) == -1);
}

static void test_widths(void) {
    CHECK(canvas_text_width(&font, 16.0f, "") == 0);
    CHECK(canvas_text_width(&font, 16.0f, "iii") < canvas_text_width(&font, 16.0f, "WWW"));
    CHECK(canvas_text_width(&font, 32.0f, "Hello") > canvas_text_width(&font, 16.0f, "Hello"));
    CHECK(canvas_text_width(&font, 16.0f, "a\xff" "b") > canvas_text_width(&font, 16.0f, "ab"));
}

/* Ink lands where the text is, and only there. */
static void test_drawing_lands_where_it_should(void) {
    static uint32_t px[64 * 200];
    struct canvas c = {px, 200, 64, 200};
    int32_t end, inked = 0, stray = 0;
    memset(px, 0, sizeof px);
    end = canvas_text(&c, &font, 10, 40, 24.0f, "Hello", 0xffffffffu);
    for (int32_t y = 0; y < 64; y++) {
        for (int32_t x = 0; x < 200; x++) {
            bool inside = x >= 10 && x <= end + 2 && y >= 40 - 24 && y <= 40 + 8;
            inked += inside && px[y * 200 + x] != 0;
            stray += !inside && px[y * 200 + x] != 0;
        }
    }
    CHECK(inked > 50 && stray == 0);
    CHECK(end > 10 + 40 && end == 10 + canvas_text_width(&font, 24.0f, "Hello"));
    canvas_text(&c, &font, 190, 2, 24.0f, "Clipped at the edge", 0xffffffffu);
    canvas_text(&c, &font, 0, 60, 500.0f, "W", 0xffffffffu); /* past the glyph box: skipped */
}

/* A font is one of the system's by the file it was loaded from, and unknown until that is said. */
static void test_a_font_says_which_it_is(void) {
    CHECK(font.number == CANVAS_FONTS);
    CHECK(canvas_font_is(&font, "/usr/share/fonts/inter/Inter-Medium.ttf") && font.number == CANVAS_FONT_INTER);
    CHECK(canvas_font_is(&font, "Go-Mono.ttf") && font.number == CANVAS_FONT_GO_MONO);
    CHECK(!canvas_font_is(&font, "/home/me/Comic.ttf") && font.number == CANVAS_FONTS);
    CHECK(!canvas_font_is(&font, "/usr/share/fonts/go/") && font.number == CANVAS_FONTS);
}

int main(void) {
    load_the_go_font();
    RUN(test_utf8_decodes_what_is_valid);
    RUN(test_utf8_refuses_what_is_not);
    RUN(test_fonts_load_or_refuse);
    if (ttf != NULL) {
        RUN(test_a_font_says_which_it_is);
        RUN(test_widths);
        RUN(test_drawing_lands_where_it_should);
    }
    canvas_font_free(&font);
    free(ttf);
    return check_failures != 0;
}
