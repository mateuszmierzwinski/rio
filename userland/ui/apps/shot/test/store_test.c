/* store: the folders made, a picture written under a new name and read back, names taken never written over. */
#include "store.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "picture.h"
#include "shotname.h"

static char home[256];
static uint32_t px[6] = {0xff102030u, 0xff405060u, 0xff708090u, 0xffa0b0c0u, 0xffd0e0f0u, 0xff112233u};
static const struct canvas picture = {px, 3, 2, 3};

static struct tm moment(void) {
    return (struct tm){.tm_year = 126, .tm_mon = 11, .tm_mday = 30, .tm_hour = 9, .tm_min = 5, .tm_sec = 7};
}

/* A home of this test's own under the test's temporary directory. */
static void make_home(const char *name) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(home, sizeof home, "%s/%s-%d", tmp != NULL ? tmp : "/tmp", name, (int)getpid());
    CHECK(mkdir(home, 0700) == 0);
}

static unsigned mode_of(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 ? (unsigned)(st.st_mode & 07777) : 0u;
}

static bool same_as_the_picture(const char *path) {
    struct canvas back = {NULL, 0, 0, 0};
    bool same = picture_load(path, &back) == 0 && back.width == 3 && back.height == 2 && memcmp(back.px, px, sizeof px) == 0;
    free(back.px);
    return same;
}

static void test_the_folders_are_made(void) {
    char folder[SHOT_PATH_MAX], expected[SHOT_PATH_MAX];
    make_home("folders");
    snprintf(expected, sizeof expected, "%s/Pictures/Screenshots", home);
    CHECK(store_folder(home, folder, sizeof folder) == 0 && strcmp(folder, expected) == 0 && mode_of(folder) == 0755);
    CHECK(store_folder(home, folder, sizeof folder) == 0); /* there already: as good */
}

static void test_no_folder_where_a_file_stands(void) {
    char folder[SHOT_PATH_MAX], in_the_way[SHOT_PATH_MAX];
    FILE *f;
    make_home("blocked");
    snprintf(in_the_way, sizeof in_the_way, "%s/Pictures", home);
    f = fopen(in_the_way, "w");
    CHECK(f != NULL && fclose(f) == 0);
    CHECK(store_folder(home, folder, sizeof folder) == -1 && errno == ENOTDIR);
    CHECK(store_folder(home, folder, 8) == -1 && errno == ENAMETOOLONG);
}

static void test_a_picture_is_written_and_read_back(void) {
    char folder[SHOT_PATH_MAX], path[SHOT_PATH_MAX];
    struct tm when = moment();
    make_home("written");
    CHECK(store_folder(home, folder, sizeof folder) == 0);
    CHECK(store_new(folder, &when, &picture, path, sizeof path) == 0);
    CHECK(strstr(path, "/Pictures/Screenshots/Screenshot 2026-12-30 at 09.05.07.png") != NULL);
    CHECK(mode_of(path) == 0644 && same_as_the_picture(path));
}

static void test_a_taken_name_is_never_written_over(void) {
    char folder[SHOT_PATH_MAX], first[SHOT_PATH_MAX], second[SHOT_PATH_MAX], third[SHOT_PATH_MAX], dangling[SHOT_PATH_MAX + 64];
    struct tm when = moment();
    make_home("numbered");
    CHECK(store_folder(home, folder, sizeof folder) == 0 && store_new(folder, &when, &picture, first, sizeof first) == 0);
    CHECK(truncate(first, 5) == 0); /* somebody's file now: it must stay as it is */
    snprintf(dangling, sizeof dangling, "%s/Screenshot 2026-12-30 at 09.05.07 (2).png", folder);
    CHECK(symlink("/nonexistent/elsewhere.png", dangling) == 0); /* a link in the way is a name taken, and is not followed */
    CHECK(store_new(folder, &when, &picture, second, sizeof second) == 0 && strstr(second, " (3).png") != NULL);
    CHECK(store_new(folder, &when, &picture, third, sizeof third) == 0 && strstr(third, " (4).png") != NULL);
    CHECK(access(first, F_OK) == 0 && mode_of(first) == 0644 && !same_as_the_picture(first) && same_as_the_picture(second));
    CHECK(access("/nonexistent/elsewhere.png", F_OK) != 0);
}

static void test_what_is_not_written(void) {
    char folder[SHOT_PATH_MAX], path[SHOT_PATH_MAX], missing[SHOT_PATH_MAX];
    struct tm when = moment();
    const struct canvas none = {NULL, 3, 2, 3}, flat = {px, 3, 0, 3};
    make_home("refused");
    CHECK(store_folder(home, folder, sizeof folder) == 0);
    CHECK(store_new(folder, &when, &none, path, sizeof path) == -1 && errno == EINVAL);
    CHECK(store_new(folder, &when, &flat, path, sizeof path) == -1 && errno == EINVAL);
    snprintf(missing, sizeof missing, "%s/not-there", home);
    CHECK(store_new(missing, &when, &picture, path, sizeof path) == -1 && errno == ENOENT);
    CHECK(store_new(folder, &when, &picture, path, 20) == -1 && errno == ENAMETOOLONG);
    when.tm_mon = 40;
    CHECK(store_new(folder, &when, &picture, path, sizeof path) == -1);
}

static void test_the_tools_own_file_is_written_over(void) {
    char folder[SHOT_PATH_MAX], path[SHOT_PATH_MAX], missing[SHOT_PATH_MAX];
    struct tm when = moment();
    uint32_t marked[6] = {0xffff0000u, 0xffff0000u, 0xff708090u, 0xffa0b0c0u, 0xffd0e0f0u, 0xff112233u};
    const struct canvas with_marks = {marked, 3, 2, 3};
    struct canvas back = {NULL, 0, 0, 0};
    make_home("over");
    CHECK(store_folder(home, folder, sizeof folder) == 0 && store_new(folder, &when, &picture, path, sizeof path) == 0);
    CHECK(store_over(path, &with_marks) == 0 && picture_load(path, &back) == 0 && back.px[0] == 0xffff0000u);
    free(back.px);
    snprintf(missing, sizeof missing, "%s/not-there/x.png", home);
    CHECK(store_over(missing, &with_marks) == -1);
}

int main(void) {
    RUN(test_the_folders_are_made);
    RUN(test_no_folder_where_a_file_stands);
    RUN(test_a_picture_is_written_and_read_back);
    RUN(test_a_taken_name_is_never_written_over);
    RUN(test_what_is_not_written);
    RUN(test_the_tools_own_file_is_written_over);
    return check_failures != 0;
}
