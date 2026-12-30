/* screen: what is no framebuffer is refused; the window list is asked for and read, and not without a server. */
#include "screen.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"

static char status_path[256], list_path[256], plain_path[256];

static void write_file(const char *path, const char *text) {
    FILE *f = fopen(path, "w");
    CHECK(f != NULL && fputs(text, f) >= 0 && fclose(f) == 0);
}

static void make_paths(void) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(status_path, sizeof status_path, "%s/status-%d", tmp != NULL ? tmp : "/tmp", (int)getpid());
    snprintf(list_path, sizeof list_path, "%s/windows-%d", tmp != NULL ? tmp : "/tmp", (int)getpid());
    snprintf(plain_path, sizeof plain_path, "%s/plain-%d", tmp != NULL ? tmp : "/tmp", (int)getpid());
}

static void test_what_is_no_framebuffer_is_refused(void) {
    struct canvas out = {NULL, 0, 0, 0};
    write_file(plain_path, "four thousand bytes of nothing in particular");
    CHECK(screen_read(plain_path, &out) == -1 && errno != 0 && out.px == NULL);
    CHECK(screen_read("/nonexistent/fb0", &out) == -1 && errno == ENOENT && out.px == NULL);
}

/* The server is this test itself: SIGWINCH does nothing to a program that
 * does not ask for it, and the list written beforehand is what is read
 * once the wait for a newer one is over. */
static void test_the_list_is_asked_for_and_read(void) {
    struct canvas_rect window[4];
    char status[64];
    snprintf(status, sizeof status, "pid: %d\ncomposing: on a processor (canvas)\n", (int)getpid());
    write_file(status_path, status);
    write_file(list_path, "10 20 300 200\n0 0 1280 720\n");
    CHECK(screen_windows(status_path, list_path, 1280, 720, window, 4) == 2);
    CHECK(window[0].x == 10 && window[0].y == 20 && window[0].w == 300 && window[1].w == 1280);
}

static void test_no_server_no_list(void) {
    struct canvas_rect window[4];
    write_file(list_path, "10 20 300 200\n");
    write_file(status_path, "composing: on a processor (canvas)\n"); /* names no pid */
    CHECK(screen_windows(status_path, list_path, 1280, 720, window, 4) == 0);
    CHECK(screen_windows("/nonexistent/status", list_path, 1280, 720, window, 4) == 0);
    write_file(status_path, "pid: 4194000\n"); /* a pid nobody has */
    CHECK(screen_windows(status_path, list_path, 1280, 720, window, 4) == 0);
}

static void test_a_server_with_no_list(void) {
    struct canvas_rect window[4];
    char status[64];
    snprintf(status, sizeof status, "pid: %d\n", (int)getpid());
    write_file(status_path, status);
    CHECK(unlink(list_path) == 0);
    CHECK(screen_windows(status_path, list_path, 1280, 720, window, 4) == 0); /* waited for, never written */
}

int main(void) {
    make_paths();
    RUN(test_what_is_no_framebuffer_is_refused);
    RUN(test_the_list_is_asked_for_and_read);
    RUN(test_no_server_no_list);
    RUN(test_a_server_with_no_list);
    return check_failures != 0;
}
