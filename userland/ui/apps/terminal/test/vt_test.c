/* The Terminal's screen (src/vt.h) and keys (src/keys.h): what the shell,
 * top and the editor send, and bytes from a program that means harm. */
#include "keys.h"
#include "vt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct vt v;

static void feed(const char *s) { vt_feed(&v, (const uint8_t *)s, (uint32_t)strlen(s)); }

/* Row y from column x, as text, trailing blanks cut. */
static const char *row(int32_t y) {
    static char text[VT_COLS_MAX + 1];
    int32_t n = v.cols;
    for (int32_t x = 0; x < v.cols; x++) text[x] = (char)v.cell[y][x].ch;
    while (n > 0 && text[n - 1] == ' ') n--;
    text[n] = '\0';
    return text;
}

static void test_text_wraps_and_scrolls(void) {
    vt_init(&v, 10, 3);
    feed("hello\r\nworld");
    CHECK(strcmp(row(0), "hello") == 0 && strcmp(row(1), "world") == 0 && v.x == 5 && v.y == 1);
    feed("1234567"); /* 12 characters on a 10-column row: wraps */
    CHECK(strcmp(row(1), "world12345") == 0 && strcmp(row(2), "67") == 0);
    feed("\r\nlast");
    CHECK(strcmp(row(0), "world12345") == 0 && strcmp(row(2), "last") == 0); /* scrolled */
}

static void test_cursor_and_erasing(void) {
    vt_init(&v, 20, 5);
    feed("abcdefgh\x1b[1;4H\x1b[K");
    CHECK(strcmp(row(0), "abc") == 0 && v.x == 3 && v.y == 0);
    feed("\x1b[3;1Hxyz\x1b[2J");
    CHECK(strcmp(row(0), "") == 0 && strcmp(row(2), "") == 0 && v.y == 2);
    feed("\x1b[Habcdef\x1b[1;3H\x1b[2P");
    CHECK(strcmp(row(0), "abef") == 0);
    feed("\x1b[2@");
    CHECK(strcmp(row(0), "ab  ef") == 0);
    feed("\x1b[999;999H");
    CHECK(v.x == 19 && v.y == 4); /* clamped to the screen */
}

static void test_colours_and_attributes(void) {
    vt_init(&v, 20, 3);
    feed("\x1b[1;31;44mR\x1b[0mn\x1b[38;5;196mx\x1b[38;2;0;200;0my\x1b[7mz");
    CHECK(v.cell[0][0].fg == 1 && v.cell[0][0].bg == 4 && (v.cell[0][0].attr & VT_BOLD));
    CHECK(v.cell[0][1].fg == VT_DEFAULT_FG && v.cell[0][1].attr == 0);
    CHECK(v.cell[0][2].fg == 9 && v.cell[0][3].fg == 10); /* bright red, bright green */
    CHECK(v.cell[0][4].attr & VT_REVERSE);
}

static void test_region_and_alternate_screen(void) {
    vt_init(&v, 10, 5);
    feed("top\r\na\r\nb\r\nc\r\nfoot\x1b[2;4r\x1b[4;1H\n");
    CHECK(strcmp(row(0), "top") == 0 && strcmp(row(1), "b") == 0 && strcmp(row(3), "") == 0 &&
          strcmp(row(4), "foot") == 0); /* only rows 2-4 scrolled */
    feed("\x1b[?1049h\x1b[HALT"); /* the cursor stays put, as in xterm: the program homes it */
    CHECK(strcmp(row(0), "ALT") == 0 && v.alt);
    feed("\x1b[?1049l");
    CHECK(strcmp(row(0), "top") == 0 && strcmp(row(4), "foot") == 0 && !v.alt);
}

static void test_it_answers_where_the_cursor_is(void) {
    char out[VT_REPLY_MAX + 1] = {0};
    vt_init(&v, 80, 24);
    feed("\x1b[5;12H\x1b[6n");
    CHECK(vt_take_reply(&v, out, VT_REPLY_MAX) == 7 && strcmp(out, "\x1b[5;12R") == 0);
    CHECK(vt_take_reply(&v, out, VT_REPLY_MAX) == 0);
}

static void test_utf8_and_titles(void) {
    vt_init(&v, 20, 3);
    feed("caf\xc3\xa9 \xe2\x94\x80\xe2\x94\x82 \xe2\x82\xac\x1b]0;a title\x07ok\x80");
    CHECK(v.cell[0][3].ch == 0xe9 && v.cell[0][5].ch == '-' && v.cell[0][6].ch == '|' && v.cell[0][8].ch == '?');
    CHECK(v.cell[0][9].ch == 'o' && v.cell[0][10].ch == 'k' && v.cell[0][11].ch == '?'); /* the title drew nothing */
}

static void test_dirty_rows(void) {
    vt_init(&v, 10, 4);
    (void)vt_take_dirty(&v);
    feed("\x1b[3;1Hx");
    CHECK(vt_take_dirty(&v) == ((1ull << 0) | (1ull << 2)) && vt_take_dirty(&v) == 0); /* where it left, where it wrote */
}

/* Any bytes at all, a screen of any size: the cursor stays on the screen,
 * the region inside it, and (under ASan) nothing is written outside the grid. */
static void test_hostile_bytes(void) {
    static const char *const nasty[] = {"\x1b[99999999999999999999;1H", "\x1b[;;;;;;;;;;;;;;;;;;;;;;;;m", "\x1b[0;0r",
                                        "\x1b[9999L\x1b[9999M\x1b[9999@\x1b[9999P\x1b[9999S\x1b[9999T", "\x1b[38;5m",
                                        "\x1b[38;2;1m", "\x1b[-5A", "\x1b]never ends"};
    uint8_t junk[512];
    struct vt *big = malloc(sizeof *big); /* its own allocation: ASan sees its edges */
    srand(20261223);
    for (uint32_t round = 0; round < 20000u; round++) {
        if (round % 500u == 0u) vt_init(big, rand() % 400 - 50, rand() % 200 - 50);
        for (uint32_t i = 0; i < sizeof junk; i++) {
            int r = rand();
            junk[i] = (uint8_t)(r % 5 == 0 ? 0x1b : (r % 7 == 0 ? '[' : (r % 3 == 0 ? '0' + r % 10 : r)));
        }
        vt_feed(big, junk, sizeof junk);
        vt_feed(big, (const uint8_t *)nasty[round % 8u], (uint32_t)strlen(nasty[round % 8u]));
        CHECK(big->x >= 0 && big->x < big->cols && big->y >= 0 && big->y < big->rows);
        CHECK(big->top >= 0 && big->top < big->bottom && big->bottom < big->rows);
        CHECK(big->cols <= VT_COLS_MAX && big->rows <= VT_ROWS_MAX && big->reply_len <= VT_REPLY_MAX);
    }
    free(big);
}

static void test_keys(void) {
    char out[KEYS_BYTES_MAX];
    CHECK(keys_bytes('a', false, out) == 1 && out[0] == 'a');
    CHECK(keys_bytes('c', true, out) == 1 && out[0] == 3 && keys_bytes('[', true, out) == 1 && out[0] == 0x1b);
    CHECK(keys_bytes(0xff0d, false, out) == 1 && out[0] == '\r' && keys_bytes(0xff08, false, out) == 1 && out[0] == 0x7f);
    CHECK(keys_bytes(0xff52, false, out) == 3 && memcmp(out, "\x1b[A", 3) == 0);
    CHECK(keys_bytes(0xffff, false, out) == 4 && memcmp(out, "\x1b[3~", 4) == 0);
    CHECK(keys_bytes(0xe9, false, out) == 2 && (uint8_t)out[0] == 0xc3 && (uint8_t)out[1] == 0xa9);
    CHECK(keys_bytes(KEYSYM_CONTROL_L, false, out) == 0 && keys_bytes(0xffe1, false, out) == 0 && keys_bytes(0x12345, true, out) == 0);
}

/* Resizing keeps what is on the screen: growing adds blank room; shrinking
 * drops rows from the top so the cursor's line stays; hostile sizes clamp. */
static void test_the_screen_is_resized(void) {
    vt_init(&v, 10, 4);
    feed("one\r\ntwo\r\nthree\r\nfour");
    vt_resize(&v, 20, 6);
    CHECK(v.cols == 20 && v.rows == 6 && v.cell[0][0].ch == 'o' && v.cell[3][0].ch == 'f' && v.y == 3 && v.x == 4);
    CHECK((v.cell[0][15].ch == 0 || v.cell[0][15].ch == ' ') && (v.cell[5][0].ch == 0 || v.cell[5][0].ch == ' '));
    feed("\r\nfive");
    CHECK(v.cell[4][0].ch == 'f' && v.cell[4][1].ch == 'i');
    vt_resize(&v, 20, 2); /* the cursor is on row 4: rows 0..2 go */
    CHECK(v.rows == 2 && v.y == 1 && v.cell[1][0].ch == 'f' && v.cell[1][1].ch == 'i' && v.cell[0][1].ch == 'o');
    CHECK(v.top == 0 && v.bottom == 1);
    vt_resize(&v, 100000, -5);
    CHECK(v.cols == VT_COLS_MAX && v.rows == 2 && v.x <= v.cols - 1);
    vt_resize(&v, 1, 100000);
    CHECK(v.cols == 2 && v.rows == VT_ROWS_MAX && v.x <= 1 && v.bottom == VT_ROWS_MAX - 1);
    feed("\x1b[60;1Hend\r\n\r\n"); /* writes and scrolls at the new bottom */
    CHECK(v.y == VT_ROWS_MAX - 1);
}

int main(void) {
    test_the_screen_is_resized();
    test_text_wraps_and_scrolls();
    test_cursor_and_erasing();
    test_colours_and_attributes();
    test_region_and_alternate_screen();
    test_it_answers_where_the_cursor_is();
    test_utf8_and_titles();
    test_dirty_rows();
    test_hostile_bytes();
    test_keys();
    return failures != 0;
}
