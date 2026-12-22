/* An unmodified Wayland client against displayd's Wayland side (plan E4.8),
 * on the host: weston's simple-shm, started as a server starts a client (its
 * end of a transport pair in WAYLAND_SOCKET), must open a window and fill it,
 * keep drawing (frame callbacks answered), and quit on Escape sent through
 * displayd's key path; its window then goes. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "check.h"
#include "chrome.h"
#include "rio-transport.h"
#include "wl_server.h"

#define W 1280
#define H 720

static struct wls server;
static struct scene scene;
static pid_t child;

static void serve(int polls) {
    struct timespec t = {0, 2000000L};
    for (int i = 0; i < polls; i++) {
        wls_poll(&server);
        nanosleep(&t, NULL);
    }
}

static uint32_t the_window(void) {
    for (uint32_t i = 0; i < SCENE_WINDOWS_MAX; i++)
        if (scene.window[i].id != 0 && wls_owner(&server, scene.window[i].id)) return scene.window[i].id;
    return 0;
}

/* Pixels of the window's content that are opaque: simple-shm's buffer is
 * XRGB8888, so all of it is. */
static long drawn_pixels(uint32_t id) {
    const struct canvas *c = scene_surface(&scene, id);
    long n = 0;
    for (int32_t y = CHROME_TITLE_HEIGHT; c != NULL && y < c->height; y++)
        for (int32_t x = 0; x < c->width; x++) n += c->px[(size_t)y * (size_t)c->stride + (size_t)x] >> 24 == 0xffu;
    return n;
}

/* The client started on its end of a pair, its descriptor kept across exec. */
static pid_t start(const char *program, int fd) {
    pid_t pid = fork();
    if (pid == 0) {
        char name[16];
        fcntl(fd, F_SETFD, 0);
        snprintf(name, sizeof name, "%d", fd);
        setenv("WAYLAND_SOCKET", name, 1);
        /* Upstream's simple-shm never destroys its keyboard proxy: under a
         * sanitizer that leak would become its exit status. Ours are checked. */
        setenv("ASAN_OPTIONS", "detect_leaks=0", 1);
        execl(program, program, (char *)NULL);
        _exit(127);
    }
    return pid;
}

/* A pixel of the animated ring (simple-shm's paint_pixels): it changes as
 * frames go by, frame callbacks answered. */
static uint32_t ring_pixel(uint32_t id) {
    const struct canvas *c = scene_surface(&scene, id);
    return c->px[(size_t)(CHROME_TITLE_HEIGHT + 128) * (size_t)c->stride + 40];
}

static void test_simple_shm_draws(void) {
    uint32_t id, before;
    serve(500);
    id = the_window();
    CHECK(id != 0);
    if (id == 0) {
        return;
    }
    CHECK(scene_surface(&scene, id)->width == 256 && scene_surface(&scene, id)->height == 256 + CHROME_TITLE_HEIGHT);
    CHECK(drawn_pixels(id) == 256L * 256L);
    before = ring_pixel(id);
    serve(100);
    CHECK(ring_pixel(id) != before);
}

static void test_escape_quits(void) {
    uint32_t id = the_window();
    int status = -1;
    wls_focus(&server, id);
    wls_key(&server, 0xff1b, true); /* Escape */
    wls_key(&server, 0xff1b, false);
    for (int i = 0; i < 500 && waitpid(child, &status, WNOHANG) == 0; i++) serve(1);
    serve(50);
    CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
    CHECK(the_window() == 0);
}

int main(int argc, char **argv) {
    struct canvas back = {calloc(W * H, 4), W, H, W}, paper = {calloc(W * H, 4), W, H, W};
    int pair[2];
    CHECK(argc == 3);
    scene_init(&scene, back, &paper);
    CHECK(wls_init(&server, &scene, NULL, argv[2]) == 0);
    CHECK(rio_transport_pair(pair) == 0 && wls_add_client(&server, pair[0]) == 0);
    child = start(argv[1], pair[1]);
    close(pair[1]);
    RUN(test_simple_shm_draws);
    RUN(test_escape_quits);
    if (waitpid(child, NULL, WNOHANG) == 0) kill(child, SIGKILL);
    wls_destroy(&server);
    free(back.px);
    free(paper.px);
    return check_failures != 0;
}
