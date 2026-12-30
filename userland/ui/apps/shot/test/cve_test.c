/* The adversarial cases (CLAUDE.md Rule 25). rio-shot is a screen-capture
 * and markup tool: what reaches it from outside is its command line, the
 * display server's two files in /run, what the framebuffer device says of
 * itself, the pointer and the keyboard, and the folder it saves into. The
 * classes that have bitten such tools elsewhere, each tried here:
 *
 *   - integer overflow from a hostile geometry (image and capture tools'
 *     width x height x 4 wrapping into a small buffer);
 *   - a parser trusting a file's lengths and numbers (overlong lines,
 *     numbers past what fits, binary bytes, no final newline);
 *   - writing over or through what is in the output folder (a name taken,
 *     a symbolic link planted under the next name: the screenshot tools'
 *     link-following class);
 *   - unbounded input growing memory without end (a stroke, a label, the
 *     list of marks, the steps to take back);
 *   - a command line that is not what it seems (delays out of range,
 *     negative, in other notations).
 *
 * Built with the address sanitizer or not, nothing here may read or write
 * out of bounds; every case also states what must come out. */
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "editor.h"
#include "fbgeom.h"
#include "geom.h"
#include "keytext.h"
#include "marks.h"
#include "panel.h"
#include "picker.h"
#include "render.h"
#include "screen.h"
#include "shotargs.h"
#include "shotname.h"
#include "store.h"
#include "winlist.h"

#define W 1280
#define H 720

static void test_delays_outside_0_to_60(void) {
    static const char *const bad[] = {"61",  "99",  "100",   "-1",  "-0",       "+1",  "1.5", "0x10", "1e1", " 5",
                                      "5 ",  "",    "six",   "5s",  "000",      "060", "\t5", "5\n",  "٥",   "4294967297",
                                      "99999999999999999999", "2147483648", "-2147483648"};
    int32_t seconds = 42;
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        char *argv[] = {"rio-shot", "-take", "screen", "-delay", (char *)bad[i]};
        struct shot_args args;
        CHECK(!shot_delay_parse(bad[i], &seconds) && seconds == 42);
        CHECK(!shot_args_parse(5, argv, &args));
    }
    for (int32_t ok = 0; ok <= SHOT_DELAY_MAX; ok++) {
        char text[8];
        snprintf(text, sizeof text, "%d", (int)ok);
        CHECK(shot_delay_parse(text, &seconds) && seconds == ok);
    }
}

static void test_a_window_list_of_huge_numbers(void) {
    static const char text[] = "99999999999999999999 0 10 10\n0 0 4294967296 10\n0 0 10 18446744073709551616\n"
                               "2147483647 2147483647 2147483647 2147483647\n-2147483648 -2147483648 5 5\n"
                               "1000001 0 5 5\n0 0 1000001 5\n-1000000 -1000000 1000000 1000000\n-1000000 -1000000 1000000 1000001\n"
                               "-999999 -999999 1000000 1000000\n";
    struct canvas_rect w[WINLIST_MAX];
    CHECK(winlist_parse(text, sizeof text - 1, W, H, w, WINLIST_MAX) == 1); /* only the last reaches the screen */
    CHECK(w[0].x == 0 && w[0].y == 0 && w[0].w == 1 && w[0].h == 1);
}

static void test_a_window_list_of_negative_sizes(void) {
    static const char text[] = "10 10 -5 50\n10 10 50 -5\n10 10 0 0\n10 10 -0 5\n-50 -50 50 50\n-50 -50 51 51\n";
    struct canvas_rect w[8];
    CHECK(winlist_parse(text, sizeof text - 1, W, H, w, 8) == 1 && w[0].x == 0 && w[0].w == 1 && w[0].h == 1);
}

static void test_a_window_list_of_overlong_lines(void) {
    static char text[70000];
    struct canvas_rect w[8];
    size_t n = 0;
    memset(text, '7', 60000); /* one number sixty thousand digits long */
    n = 60000;
    n += (size_t)snprintf(text + n, sizeof text - n, " 1 2 3\n1 2 3 4%*s\n5 6 7 8\n", 200, "");
    CHECK(winlist_parse(text, n, W, H, w, 8) == 1 && w[0].x == 5 && w[0].w == 7);
    memset(text, ' ', 60000); /* a line of blanks before four good numbers is too long too */
    CHECK(winlist_parse(text, n, W, H, w, 8) == 1 && w[0].x == 5);
}

static void test_a_window_list_of_binary_garbage(void) {
    uint8_t noise[4096];
    struct canvas_rect w[WINLIST_MAX];
    uint32_t state = 0x1234567u;
    for (uint32_t round = 0; round < 64; round++) {
        for (size_t i = 0; i < sizeof noise; i++) {
            state = state * 1664525u + 1013904223u;
            noise[i] = (uint8_t)(round % 2 == 0 ? state >> 24 : "0123456789 -\n\0"[(state >> 24) % 14]);
        }
        uint32_t found = winlist_parse((const char *)noise, sizeof noise, W, H, w, WINLIST_MAX);
        CHECK(found <= WINLIST_MAX);
        for (uint32_t i = 0; i < found; i++) {
            CHECK(w[i].x >= 0 && w[i].y >= 0 && w[i].w >= 1 && w[i].h >= 1 && w[i].x + w[i].w <= W && w[i].y + w[i].h <= H);
        }
        CHECK(winlist_server_pid((const char *)noise, sizeof noise) >= 0);
    }
}

static void test_a_window_list_of_too_many(void) {
    static char text[8192];
    struct canvas_rect w[WINLIST_MAX + 8];
    size_t n = 0;
    for (int i = 0; i < 300; i++) {
        n += (size_t)snprintf(text + n, sizeof text - n, "%d %d 10 10\n", i, i);
    }
    memset(w, 0xee, sizeof w);
    CHECK(winlist_parse(text, n, W, H, w, WINLIST_MAX + 8) == WINLIST_MAX);
    CHECK(w[WINLIST_MAX - 1].x == (int32_t)WINLIST_MAX - 1 && (uint32_t)w[WINLIST_MAX].x == 0xeeeeeeeeu); /* nothing past the 64th */
    CHECK(winlist_parse("1 2 3 4", 7, W, H, w, 1) == 1); /* no newline at the end, and nothing read past it */
}

static void test_a_status_file_that_names_no_server(void) {
    CHECK(winlist_server_pid("pid: 1\n", 7) == 0);            /* never init */
    CHECK(winlist_server_pid("pid: -1\n", 8) == 0);           /* never everybody (kill's -1) */
    CHECK(winlist_server_pid("pid: 0\n", 7) == 0);            /* never this program's own group */
    CHECK(winlist_server_pid("pid: 4194305\n", 13) == 0);     /* more than a pid can be */
    CHECK(winlist_server_pid("pid: 412 ; rm\n", 14) == 0);
    CHECK(winlist_server_pid("pid:412\n", 8) == 0 && winlist_server_pid("\0pid: 412\n", 10) == 0);
}

static void test_framebuffer_geometries_that_are_refused(void) {
    static const struct fb_geometry bad[] = {
        {0, 0, 32, 16, 8, 0, 0, 0},                               /* nothing */
        {0, 720, 32, 16, 8, 0, 5120, 5120 * 720},                 /* no width */
        {1280, 0, 32, 16, 8, 0, 5120, 5120 * 720},                /* no height */
        {8193, 1, 32, 16, 8, 0, 8193 * 4, 8193 * 4},              /* a side over 8192 */
        {1, 8193, 32, 16, 8, 0, 4, 8193 * 4},
        {0xffffffffu, 0xffffffffu, 32, 16, 8, 0, 0xffffffffu, 0xffffffffu}, /* absurd */
        {0x40000001u, 4, 32, 16, 8, 0, 4, 16},                    /* width x 4 wraps to 4 in 32 bits */
        {65536, 65536, 32, 16, 8, 0, 262144, 0xffffffffu},        /* width x height wraps to 0 */
        {1280, 720, 32, 16, 8, 0, 5119, 5120 * 720},              /* rows shorter than the width */
        {1280, 720, 32, 16, 8, 0, 5120, 5120 * 720 - 1},          /* rows past the device's end */
        {1280, 720, 32, 16, 8, 0, 0x80000000u, 0xffffffffu},      /* stride x height wraps in 32 bits */
        {1280, 720, 24, 16, 8, 0, 3840, 3840 * 720},              /* not 32 bits */
        {1280, 720, 32, 0, 8, 16, 5120, 5120 * 720},              /* BGR */
        {8192, 8192, 32, 16, 8, 0, 32768, 0xffffffffu},           /* more pixels than a PNG of ours holds */
    };
    uint8_t bytes[64] = {0};
    struct canvas out = {NULL, 0, 0, 0};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        CHECK(!fb_geometry_ok(&bad[i]));
        CHECK(!fb_picture(&bad[i], bytes, sizeof bytes, &out) && out.px == NULL);
    }
}

static void test_a_framebuffer_that_lies_about_its_length(void) {
    const struct fb_geometry g = {4, 4, 32, 16, 8, 0, 16, 64}; /* says 64 bytes; the mapping has fewer */
    uint8_t bytes[63] = {0};
    struct canvas out = {NULL, 0, 0, 0};
    CHECK(fb_geometry_ok(&g) && !fb_picture(&g, bytes, sizeof bytes, &out) && out.px == NULL);
}

static void test_a_drag_of_no_area_saves_nothing(void) {
    struct picker p;
    struct canvas_rect out = {7, 7, 7, 7};
    uint32_t px[4] = {0};
    const struct canvas frozen = {px, 2, 2, 2};
    struct canvas cut = {NULL, 0, 0, 0};
    picker_init(&p, false, NULL, 0, W, H);
    CHECK(picker_pointer(&p, 400, 300, true) == PICKER_CHANGED && picker_pointer(&p, 400, 300, false) != PICKER_TAKEN);
    CHECK(picker_pointer(&p, 400, 300, true) == PICKER_CHANGED && picker_pointer(&p, 400, 900, false) != PICKER_TAKEN);
    CHECK(picker_pointer(&p, -50, -50, true) == PICKER_CHANGED && picker_pointer(&p, -900, -900, false) != PICKER_TAKEN);
    CHECK(picker_marked(&p).w == 0);
    CHECK(!geom_crop(geom_of_drag((struct geom_point){5, 5}, (struct geom_point){5, 5}), W, H, &out) && out.x == 7);
    CHECK(!geom_cut(&frozen, (struct canvas_rect){1, 1, 0, 0}, &cut) && !geom_cut(&frozen, (struct canvas_rect){2, 2, 5, 5}, &cut));
    CHECK(cut.px == NULL);
}

static void test_rectangles_at_the_ends_of_the_numbers(void) {
    struct canvas_rect out = {7, 7, 7, 7};
    struct geom_point at = {0, 0};
    CHECK(!geom_crop((struct canvas_rect){INT32_MAX, INT32_MAX, INT32_MAX, INT32_MAX}, W, H, &out));
    CHECK(!geom_crop((struct canvas_rect){INT32_MIN, INT32_MIN, 5, 5}, W, H, &out) && out.x == 7);
    CHECK(geom_crop((struct canvas_rect){INT32_MIN, INT32_MIN, INT32_MAX, INT32_MAX}, W, H, &out) == false);
    CHECK(geom_crop((struct canvas_rect){-5, -5, INT32_MAX, INT32_MAX}, W, H, &out) && out.x == 0 && out.w == W && out.h == H);
    out = geom_of_drag((struct geom_point){INT32_MIN, INT32_MIN}, (struct geom_point){INT32_MAX, INT32_MAX});
    CHECK(out.w == INT32_MAX && out.h == INT32_MAX);
    out = geom_union((struct canvas_rect){INT32_MIN, 0, 10, 10}, (struct canvas_rect){INT32_MAX - 10, 0, 10, 10});
    CHECK(out.x == INT32_MIN && out.w == INT32_MAX);
    CHECK(geom_to_picture((struct canvas_rect){INT32_MAX - 4, 0, 4, 4}, 8192, 8192, INT32_MIN, INT32_MAX, &at) && at.x == 0 && at.y == 8191);
    CHECK(geom_fit((struct canvas_rect){0, 0, INT32_MAX, INT32_MAX}, INT32_MAX, 1).w == INT32_MAX);
    CHECK(!geom_inside((struct canvas_rect){INT32_MAX - 2, 0, 5, 5}, INT32_MIN, 0));
}

static void test_names_cannot_leave_the_folder(void) {
    struct tm when = {.tm_year = 126, .tm_mon = 11, .tm_mday = 30, .tm_hour = 9, .tm_min = 5, .tm_sec = 7};
    char out[SHOT_PATH_MAX], home[2 * SHOT_PATH_MAX];
    CHECK(shot_name(&when, 1, out, sizeof out) && strchr(out, '/') == NULL && strstr(out, "..") == NULL);
    when.tm_year = INT_MAX, when.tm_mon = INT_MIN;
    CHECK(!shot_name(&when, 1, out, sizeof out) && out[0] == '\0');
    when = (struct tm){.tm_year = -5000, .tm_mday = -1};
    CHECK(!shot_name(&when, UINT32_MAX, out, sizeof out));
    memset(home, 'h', sizeof home - 1u);
    home[0] = '/', home[sizeof home - 1u] = '\0';
    CHECK(!shot_folder(home, out, sizeof out) && out[0] == '\0'); /* a home longer than a path: refused, not cut short */
    CHECK(shot_folder("../../etc", out, sizeof out) && strcmp(out, "/root/Pictures/Screenshots") == 0);
}

static void test_a_planted_link_is_not_written_through(void) {
    char home[256], folder[SHOT_PATH_MAX], victim[SHOT_PATH_MAX], link_at[SHOT_PATH_MAX + 64], path[SHOT_PATH_MAX];
    struct tm when = {.tm_year = 126, .tm_mon = 0, .tm_mday = 2, .tm_hour = 3, .tm_min = 4, .tm_sec = 5};
    uint32_t px[1] = {0xff123456u};
    const struct canvas picture = {px, 1, 1, 1};
    struct stat st;
    FILE *f;
    snprintf(home, sizeof home, "%s/cve-%d", getenv("TEST_TMPDIR") != NULL ? getenv("TEST_TMPDIR") : "/tmp", (int)getpid());
    CHECK(mkdir(home, 0700) == 0 && store_folder(home, folder, sizeof folder) == 0);
    snprintf(victim, sizeof victim, "%s/victim", home);
    f = fopen(victim, "w");
    CHECK(f != NULL && fputs("precious", f) >= 0 && fclose(f) == 0);
    snprintf(link_at, sizeof link_at, "%s/Screenshot 2026-01-02 at 03.04.05.png", folder);
    CHECK(symlink(victim, link_at) == 0);
    CHECK(store_new(folder, &when, &picture, path, sizeof path) == 0 && strstr(path, " (2).png") != NULL);
    CHECK(stat(victim, &st) == 0 && st.st_size == 8); /* still "precious" */
    CHECK(lstat(link_at, &st) == 0 && S_ISLNK(st.st_mode)); /* and the link was not taken away */
}

static void test_marks_without_end(void) {
    struct editor *e = malloc(sizeof *e);
    uint32_t state = 99u;
    if (e == NULL) {
        CHECK(e != NULL);
        return;
    }
    editor_init(e, NULL);
    for (uint32_t i = 0; i < 3u * MARKS_MAX; i++) { /* three times as many strokes as the list holds */
        (void)editor_press(e, (struct geom_point){(int32_t)i, 5});
        (void)editor_release(e, (struct geom_point){(int32_t)i + 9, 50});
    }
    CHECK(e->marks.count == MARKS_MAX && !e->marks.open);
    (void)editor_undo(e);
    CHECK(editor_press(e, (struct geom_point){0, 0}));
    for (uint32_t i = 0; i < 4u * MARK_POINTS_MAX; i++) { /* a stroke of four times as many points */
        state = state * 1664525u + 1013904223u;
        (void)editor_move(e, (struct geom_point){(int32_t)state, (int32_t)(state >> 7)}); /* anywhere an int reaches */
    }
    CHECK(marks_open(&e->marks)->points == MARK_POINTS_MAX && editor_release(e, (struct geom_point){INT32_MIN, INT32_MAX}));
    CHECK(e->marks.mark[MARKS_MAX - 1u].point[5].x <= MARK_REACH && e->marks.mark[MARKS_MAX - 1u].point[5].x >= -MARK_REACH);
    editor_free(e);
    free(e);
}

static void test_a_label_without_end(void) {
    struct editor *e = malloc(sizeof *e);
    uint32_t px[16 * 16];
    struct canvas picture = {px, 16, 16, 16};
    if (e == NULL) {
        CHECK(e != NULL);
        return;
    }
    editor_init(e, NULL);
    CHECK(editor_choose_tool(e, TOOL_TEXT) && editor_press(e, (struct geom_point){INT32_MAX, INT32_MIN}));
    for (uint32_t i = 0; i < 5000; i++) {
        CHECK(editor_key(e, i % 3 == 0 ? 0x0101f600u : i % 3 == 1 ? 0xffffffffu : 'w')); /* four bytes, none, one */
    }
    CHECK(strlen(marks_open(&e->marks)->text) < MARK_TEXT_MAX && strlen(marks_open(&e->marks)->text) >= MARK_TEXT_MAX - 4u);
    for (uint32_t i = 0; i < 5000; i++) {
        CHECK(editor_key(e, KEY_BACKSPACE)); /* more than there are characters */
    }
    CHECK(marks_open(&e->marks)->text[0] == '\0');
    memset(px, 0xff, sizeof px);
    render_open(&picture, &e->marks, NULL); /* a caret a million pixels off the picture draws nothing */
    CHECK(px[0] == 0xffffffffu && editor_key(e, KEY_RETURN) && e->marks.count == 0);
    editor_free(e);
    free(e);
}

static void test_marks_at_the_ends_of_the_numbers(void) {
    struct marks *m = malloc(sizeof *m);
    uint32_t px[16 * 16];
    struct canvas picture = {px, 16, 16, 16};
    float xy[6];
    if (m == NULL) {
        CHECK(m != NULL);
        return;
    }
    marks_init(m);
    memset(px, 0, sizeof px);
    CHECK(marks_begin(m, MARK_BOX, 0xffff0000u, INT32_MAX, (struct geom_point){INT32_MIN, INT32_MIN}));
    CHECK(marks_extend(m, (struct geom_point){INT32_MAX, INT32_MAX}) && marks_finish(m));
    CHECK(marks_begin(m, MARK_ARROW, 0xffff0000u, INT32_MIN, (struct geom_point){INT32_MAX, 0}));
    CHECK(marks_extend(m, (struct geom_point){INT32_MIN, 0}) && marks_finish(m));
    CHECK(marks_begin(m, MARK_HIGHLIGHT, 0xffff0000u, 100000, (struct geom_point){3, 3}) && marks_finish(m));
    CHECK(marks_drag(m, 0, INT32_MAX, INT32_MIN) && marks_drag(m, 0, INT32_MAX, INT32_MIN) && marks_drop(m, 0, INT32_MIN, INT32_MAX));
    CHECK(m->mark[0].a.x <= MARK_REACH && m->mark[0].a.y >= -MARK_REACH);
    CHECK(marks_hit(m, (struct geom_point){INT32_MAX, INT32_MIN}, INT32_MAX) + marks_hit(m, (struct geom_point){0, 0}, INT32_MIN) >= -2);
    (void)marks_label_at(m, (struct geom_point){INT32_MIN, INT32_MAX});
    render_marks(&picture, m, NULL);
    CHECK(!render_arrow_head((struct geom_point){INT32_MAX, INT32_MAX}, (struct geom_point){INT32_MAX, INT32_MAX}, INT32_MAX, xy));
    CHECK(render_arrow_head((struct geom_point){INT32_MIN, 0}, (struct geom_point){INT32_MAX, 0}, INT32_MAX, xy));
    CHECK(render_arrow_head_length(INT32_MAX) == 256 && render_arrow_head_length(INT32_MIN) == 12);
    marks_free(m);
    free(m);
}

static void test_a_pointer_outside_everything(void) {
    struct panel_control hit = {PANEL_GROUPS, 0};
    struct picker p;
    CHECK(!panel_at(INT32_MIN, INT32_MIN, &hit) && !panel_at(INT32_MAX, INT32_MAX, &hit) && hit.group == PANEL_GROUPS);
    picker_init(&p, true, NULL, 0, 0, 0); /* a screen of no size */
    CHECK(picker_pointer(&p, INT32_MAX, INT32_MIN, true) == PICKER_CHANGED && picker_marked(&p).w == 0);
    picker_init(&p, false, NULL, 0, W, H);
    CHECK(picker_pointer(&p, INT32_MIN, INT32_MIN, true) == PICKER_CHANGED && picker_pointer(&p, INT32_MAX, INT32_MAX, true) == PICKER_CHANGED);
    CHECK(picker_marked(&p).w == W - 1 && picker_marked(&p).h == H - 1);
}

static void test_no_window_list_without_asking_a_real_server(void) {
    struct canvas_rect w[4];
    CHECK(screen_windows("/nonexistent/status", "/nonexistent/windows", W, H, w, 4) == 0);
    CHECK(screen_windows("/proc/self/environ", "/dev/zero", W, H, w, 4) == 0); /* not a status file: nothing is signalled, nothing read */
}

int main(void) {
    RUN(test_delays_outside_0_to_60);
    RUN(test_a_window_list_of_huge_numbers);
    RUN(test_a_window_list_of_negative_sizes);
    RUN(test_a_window_list_of_overlong_lines);
    RUN(test_a_window_list_of_binary_garbage);
    RUN(test_a_window_list_of_too_many);
    RUN(test_a_status_file_that_names_no_server);
    RUN(test_framebuffer_geometries_that_are_refused);
    RUN(test_a_framebuffer_that_lies_about_its_length);
    RUN(test_a_drag_of_no_area_saves_nothing);
    RUN(test_rectangles_at_the_ends_of_the_numbers);
    RUN(test_names_cannot_leave_the_folder);
    RUN(test_a_planted_link_is_not_written_through);
    RUN(test_marks_without_end);
    RUN(test_a_label_without_end);
    RUN(test_marks_at_the_ends_of_the_numbers);
    RUN(test_a_pointer_outside_everything);
    RUN(test_no_window_list_without_asking_a_real_server);
    return check_failures != 0;
}
