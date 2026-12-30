/* store: programs read warily and written safely; names that may and may not be. */
#include "store.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"

static char folder[STORE_PATH - 128u];
static char text[LOGO_TEXT_MAX + 1u];

static const char *in(const char *name) {
    static char path[4][STORE_PATH];
    static unsigned next;
    char *out = path[next++ % 4u];
    snprintf(out, STORE_PATH, "%s/%s", folder, name);
    return out;
}

static void test_names(void) {
    char long_name[STORE_NAME_MAX + 2u];
    memset(long_name, 'a', sizeof long_name - 1u);
    long_name[sizeof long_name - 1u] = '\0';
    CHECK(store_name_ok("house.logo") && store_name_ok("my house 2.clogo") && store_name_ok("\u00e9t\u00e9s.logo"));
    CHECK(!store_name_ok("") && !store_name_ok(NULL) && !store_name_ok(".") && !store_name_ok("..") && !store_name_ok(".hidden"));
    CHECK(!store_name_ok("a/b") && !store_name_ok("a\nb") && !store_name_ok("a\x7f") && !store_name_ok(long_name));
    long_name[STORE_NAME_MAX] = '\0';
    CHECK(store_name_ok(long_name));
}

static void test_paths(void) {
    CHECK(store_path_ok("/root/Documents/Logo/house.logo") && store_path_ok("/a"));
    CHECK(!store_path_ok("house.logo") && !store_path_ok("/root/../etc/passwd") && !store_path_ok("/root/") && !store_path_ok(NULL));
    CHECK(!store_path_ok("/root/.bashrc") && !store_path_ok("/root/a\tb") && !store_path_ok(""));
}

static void test_the_style_is_in_the_name(void) {
    char path[32] = "/a/house";
    CHECK(store_style_of("/a/house.clogo") == STYLE_C && store_style_of("/a/house.CLOGO") == STYLE_C);
    CHECK(store_style_of("/a/house.logo") == STYLE_CLASSIC && store_style_of("/a/house") == STYLE_CLASSIC && store_style_of(NULL) == STYLE_CLASSIC);
    CHECK(store_style_of("/a/clogo") == STYLE_CLASSIC && store_style_of("/a/x.clogo.txt") == STYLE_CLASSIC);
    CHECK(strcmp(store_suffix(STYLE_C), ".clogo") == 0 && strcmp(store_suffix(STYLE_CLASSIC), ".logo") == 0);
    CHECK(store_add_suffix(path, sizeof path, ".logo") && strcmp(path, "/a/house.logo") == 0);
    CHECK(store_add_suffix(path, sizeof path, ".LOGO") && strcmp(path, "/a/house.logo") == 0); /* there already */
    CHECK(!store_add_suffix(path, 16, ".clogo") && strcmp(path, "/a/house.logo") == 0);        /* no room: left alone */
}

static void test_written_and_read_back(void) {
    const char *path = in("square.logo");
    uint32_t n = 99;
    CHECK(store_write(path, "repeat 4 [fd 100 rt 90]\n", 24, false) == STORE_OK);
    CHECK(store_read(path, text, sizeof text, &n) == STORE_OK && n == 24 && strcmp(text, "repeat 4 [fd 100 rt 90]\n") == 0);
    CHECK(store_write(path, "", 0, true) == STORE_OK && store_read(path, text, sizeof text, &n) == STORE_OK && n == 0);
}

static void test_never_over_a_file_unasked(void) {
    const char *path = in("kept.logo");
    uint32_t n;
    CHECK(store_write(path, "fd 1", 4, false) == STORE_OK);
    CHECK(store_write(path, "fd 2", 4, false) == STORE_EXISTS);
    CHECK(store_read(path, text, sizeof text, &n) == STORE_OK && strcmp(text, "fd 1") == 0); /* as it was */
    CHECK(store_write(path, "fd 2", 4, true) == STORE_OK && store_read(path, text, sizeof text, &n) == STORE_OK && strcmp(text, "fd 2") == 0);
}

static void test_never_through_a_link(void) {
    const char *victim = in("victim.txt"), *link = in("link.logo"), *dangling = in("dangling.logo");
    uint32_t n;
    CHECK(store_write(victim, "precious", 8, false) == STORE_OK && symlink(victim, link) == 0);
    CHECK(store_write(link, "fd 1", 4, false) == STORE_IS_LINK && store_write(link, "fd 1", 4, true) == STORE_IS_LINK);
    CHECK(store_read(victim, text, sizeof text, &n) == STORE_OK && strcmp(text, "precious") == 0);
    CHECK(symlink(in("nowhere"), dangling) == 0 && store_write(dangling, "fd 1", 4, true) == STORE_IS_LINK);
    CHECK(access(in("nowhere"), F_OK) != 0);
}

static void test_what_is_not_written(void) {
    CHECK(store_write("relative.logo", "x", 1, true) == STORE_BAD_NAME && store_write(in(".hidden"), "x", 1, true) == STORE_BAD_NAME);
    CHECK(store_write(in("../escape.logo"), "x", 1, true) == STORE_BAD_NAME);
    CHECK(mkdir(in("a-folder.logo"), 0700) == 0 && store_write(in("a-folder.logo"), "x", 1, true) == STORE_NOT_PLAIN);
    CHECK(store_write(in("no-such-folder/x.logo"), "x", 1, true) == STORE_FAILED);
}

static void test_what_is_not_read(void) {
    static char big[LOGO_TEXT_MAX + 2u];
    uint32_t n = 5;
    int fd;
    CHECK(store_read(in("nothing.logo"), text, sizeof text, &n) == STORE_MISSING && n == 0);
    CHECK(store_read(folder, text, sizeof text, &n) == STORE_NOT_PLAIN);
    CHECK(store_write(in("binary.logo"), "fd\0 1", 5, false) == STORE_OK && store_read(in("binary.logo"), text, sizeof text, &n) == STORE_NOT_TEXT);
    memset(big, 'x', sizeof big);
    CHECK(store_write(in("big.logo"), big, LOGO_TEXT_MAX + 1u, false) == STORE_OK);
    CHECK(store_read(in("big.logo"), text, sizeof text, &n) == STORE_TOO_LARGE);
    CHECK(store_write(in("full.logo"), big, LOGO_TEXT_MAX, false) == STORE_OK && store_read(in("full.logo"), text, sizeof text, &n) == STORE_OK);
    CHECK(n == LOGO_TEXT_MAX && store_read(in("full.logo"), text, 100, &n) == STORE_TOO_LARGE); /* never more than the room */
    CHECK(store_read(in("full.logo"), text, 0, &n) == STORE_FAILED);
    fd = open(in("endless"), O_RDWR | O_CREAT, 0600);
    CHECK(fd >= 0 && ftruncate(fd, 1 << 30) == 0 && close(fd) == 0); /* says it is a gigabyte */
    CHECK(store_read(in("endless"), text, sizeof text, &n) == STORE_TOO_LARGE);
    CHECK(mkfifo(in("pipe.logo"), 0600) == 0 && store_read(in("pipe.logo"), text, sizeof text, &n) == STORE_NOT_PLAIN); /* and does not wait on it */
}

static void test_the_folder(void) {
    char made[STORE_PATH];
    struct stat st;
    CHECK(store_folder(folder, made, sizeof made) && stat(made, &st) == 0 && S_ISDIR(st.st_mode));
    CHECK(strcmp(made + strlen(folder), "/Documents/Logo") == 0 && store_folder(folder, made, sizeof made)); /* twice is fine */
    CHECK(!store_folder(NULL, made, sizeof made) && !store_folder("relative", made, sizeof made) && !store_folder(folder, made, 8));
    CHECK(store_said(STORE_EXISTS)[0] != '\0' && store_said(STORE_RESULTS)[0] == '\0' && store_said(STORE_OK)[0] == '\0');
}

int main(void) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(folder, sizeof folder, "%s/store-%ld", tmp != NULL ? tmp : "/tmp", (long)getpid());
    CHECK(mkdir(folder, 0700) == 0);
    RUN(test_names);
    RUN(test_paths);
    RUN(test_the_style_is_in_the_name);
    RUN(test_written_and_read_back);
    RUN(test_never_over_a_file_unasked);
    RUN(test_never_through_a_link);
    RUN(test_what_is_not_written);
    RUN(test_what_is_not_read);
    RUN(test_the_folder);
    return check_failures != 0;
}
