/* fileio: bytes written and read back, a file longer than it may be refused
 * unread, a write leaving nothing beside the file, and the names' endings.
 * In the test's own temporary directory. */
#include "fileio.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "check.h"

static void path_in_tmp(char *path, size_t room, const char *name) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(path, room, "%s/%s", tmp != NULL ? tmp : "/tmp", name);
}

static void test_written_and_read_back(void) {
    static const uint8_t bytes[] = {0, 1, 2, 255, 0, 10, 13, 26};
    char path[512], beside[520];
    size_t n = 0;
    uint8_t *back;
    path_in_tmp(path, sizeof path, "fileio_test.rimg");
    snprintf(beside, sizeof beside, "%s.part", path);
    CHECK(fileio_write(path, bytes, sizeof bytes) == 0);
    CHECK(access(beside, F_OK) != 0); /* nothing is left beside it */
    back = fileio_read(path, 100, &n);
    CHECK(back != NULL && n == sizeof bytes && memcmp(back, bytes, n) == 0);
    free(back);
    CHECK(fileio_write(path, bytes, 3) == 0); /* written over: the new file, whole */
    back = fileio_read(path, 3, &n);
    CHECK(back != NULL && n == 3);
    free(back);
    CHECK(unlink(path) == 0);
}

static void test_what_is_not_read(void) {
    static const uint8_t bytes[10] = {1};
    char path[512], missing[512], dir[512];
    size_t n = 9;
    path_in_tmp(path, sizeof path, "fileio_test.bin");
    path_in_tmp(missing, sizeof missing, "fileio_test.none");
    path_in_tmp(dir, sizeof dir, "");
    CHECK(fileio_write(path, bytes, sizeof bytes) == 0);
    CHECK(fileio_read(path, 9, &n) == NULL && errno == EFBIG && n == 0); /* longer than it may be */
    CHECK(fileio_read(missing, 100, &n) == NULL && errno == ENOENT && n == 0);
    CHECK(fileio_read(dir, 100, &n) == NULL && n == 0); /* a folder is no file */
    CHECK(fileio_write(path, bytes, 0) == 0 && fileio_read(path, 100, &n) == NULL && errno == EINVAL); /* an empty file */
    CHECK(unlink(path) == 0);
}

static void test_what_is_not_written(void) {
    static const uint8_t bytes[4] = {1, 2, 3, 4};
    char path[512], inside[600], too_long[1100];
    path_in_tmp(path, sizeof path, "fileio_test.gone");
    snprintf(inside, sizeof inside, "%s/no-such-folder/file", path);
    memset(too_long, 'a', sizeof too_long - 1u);
    too_long[0] = '/', too_long[sizeof too_long - 1u] = '\0';
    CHECK(fileio_write(inside, bytes, sizeof bytes) == -1 && errno == ENOENT);
    CHECK(fileio_write(too_long, bytes, sizeof bytes) == -1 && errno == ENAMETOOLONG);
}

static void test_endings(void) {
    char name[16] = "picture", full[12] = "abcdefg.rim", exact[13] = "abcdefg";
    CHECK(fileio_is_named("a.rimg", ".rimg") && fileio_is_named("/x/Y.RIMG", ".rimg") && fileio_is_named("a.b.png", ".png"));
    CHECK(!fileio_is_named(".rimg", ".rimg") && !fileio_is_named("/x/.rimg", ".rimg")); /* nothing before the ending */
    CHECK(!fileio_is_named("a.rim", ".rimg") && !fileio_is_named("rimg", ".rimg") && !fileio_is_named("", ".rimg"));
    CHECK(!fileio_is_named("a.rimg.png", ".rimg"));
    CHECK(fileio_name(name, sizeof name, ".rimg") && strcmp(name, "picture.rimg") == 0);
    CHECK(fileio_name(name, sizeof name, ".rimg") && strcmp(name, "picture.rimg") == 0); /* not twice */
    CHECK(!fileio_name(full, sizeof full, ".rimg") && strcmp(full, "abcdefg.rim") == 0);   /* no room: left alone */
    CHECK(fileio_name(exact, sizeof exact, ".rimg") && strcmp(exact, "abcdefg.rimg") == 0); /* room to the byte */
}

int main(void) {
    RUN(test_written_and_read_back);
    RUN(test_what_is_not_read);
    RUN(test_what_is_not_written);
    RUN(test_endings);
    return check_failures != 0;
}
