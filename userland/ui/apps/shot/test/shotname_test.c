/* shotname: the folder under a home, the name of a moment, the numbered names, and what is refused. */
#include "shotname.h"

#include <string.h>

#include "check.h"

static struct tm moment(void) {
    return (struct tm){.tm_year = 126, .tm_mon = 11, .tm_mday = 30, .tm_hour = 9, .tm_min = 5, .tm_sec = 7};
}

static void test_folders(void) {
    char out[SHOT_PATH_MAX];
    CHECK(shot_folder("/home/matt", out, sizeof out) && strcmp(out, "/home/matt/Pictures/Screenshots") == 0);
    CHECK(shot_pictures_folder("/home/matt", out, sizeof out) && strcmp(out, "/home/matt/Pictures") == 0);
    CHECK(shot_folder(NULL, out, sizeof out) && strcmp(out, "/root/Pictures/Screenshots") == 0);
    CHECK(shot_folder("", out, sizeof out) && strcmp(out, "/root/Pictures/Screenshots") == 0);
    CHECK(shot_folder("relative/home", out, sizeof out) && strcmp(out, "/root/Pictures/Screenshots") == 0);
}

static void test_folders_with_no_room(void) {
    char out[16] = "untouched";
    CHECK(!shot_folder("/home/matt", out, sizeof out) && out[0] == '\0');
    CHECK(!shot_pictures_folder("/home/matt", out, 0));
}

static void test_names(void) {
    struct tm when = moment();
    char out[64];
    CHECK(shot_name(&when, 1, out, sizeof out) && strcmp(out, "Screenshot 2026-12-30 at 09.05.07.png") == 0);
    CHECK(shot_name(&when, 2, out, sizeof out) && strcmp(out, "Screenshot 2026-12-30 at 09.05.07 (2).png") == 0);
    CHECK(shot_name(&when, 999, out, sizeof out) && strcmp(out, "Screenshot 2026-12-30 at 09.05.07 (999).png") == 0);
    CHECK(shot_path("/root/Pictures/Screenshots", &when, 3, out + 0, 0) == false);
}

static void test_refused_names(void) {
    struct tm when = moment();
    char out[64] = "untouched";
    CHECK(!shot_name(&when, 0, out, sizeof out) && out[0] == '\0');
    CHECK(!shot_name(&when, 1000, out, sizeof out) && !shot_name(NULL, 1, out, sizeof out));
    CHECK(!shot_name(&when, 1, out, 10) && out[0] == '\0');
    when.tm_mon = 12;
    CHECK(!shot_name(&when, 1, out, sizeof out));
    when = moment(), when.tm_year = 69;
    CHECK(!shot_name(&when, 1, out, sizeof out));
    when = moment(), when.tm_hour = 24;
    CHECK(!shot_name(&when, 1, out, sizeof out));
}

static void test_paths(void) {
    struct tm when = moment();
    char out[SHOT_PATH_MAX], small[40];
    CHECK(shot_path("/root/Pictures/Screenshots", &when, 2, out, sizeof out) &&
          strcmp(out, "/root/Pictures/Screenshots/Screenshot 2026-12-30 at 09.05.07 (2).png") == 0);
    CHECK(!shot_path("/root/Pictures/Screenshots", &when, 2, small, sizeof small) && small[0] == '\0');
    CHECK(!shot_path(NULL, &when, 1, out, sizeof out) && !shot_path("/root", &when, 0, out, sizeof out));
}

int main(void) {
    RUN(test_folders);
    RUN(test_folders_with_no_room);
    RUN(test_names);
    RUN(test_refused_names);
    RUN(test_paths);
    return check_failures != 0;
}
