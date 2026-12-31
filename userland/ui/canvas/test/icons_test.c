/* icons: an icon is drawn from the picture that fits its size, read from files where they are; a missing one keeps its drawn mark. */
#include "icons.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "check.h"

/* A 2x1 PNG: red at half alpha, then a clear pixel (picture_test's). */
static const uint8_t png[] = {0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x01, 0x08, 0x06, 0x00, 0x00, 0x00, 0xf4, 0x22, 0x7f, 0x8a, 0x00, 0x00, 0x00, 0x11, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xd0, 0xc0, 0xf0, 0x9f, 0x81, 0x01, 0x00, 0x0d, 0x7e, 0x02, 0x7f, 0x21, 0xdf, 0xa9, 0x98, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82};

static void put_file(const char *dir, const char *size, const char *name) {
    char path[512];
    FILE *f;
    snprintf(path, sizeof path, "%s/%s", dir, size);
    (void)mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/%s/%s.png", dir, size, name);
    f = fopen(path, "wb");
    if (f != NULL) {
        fwrite(png, 1, sizeof png, f);
        fclose(f);
    }
}

static void test_the_picture_that_fits(void) {
    static uint32_t px[64 * 64], small_px[16 * 16], large_px[64 * 64];
    struct canvas c = {px, 64, 64, 64}, small = {small_px, 16, 16, 16}, large = {large_px, 64, 64, 64};
    for (int i = 0; i < 16 * 16; i++) {
        small_px[i] = 0xff0000ffu;
    }
    for (int i = 0; i < 64 * 64; i++) {
        large_px[i] = 0xff00ff00u;
    }
    icon_use_picture(ICON_HOME, &large);
    icon_use_picture(ICON_HOME, &small);
    icon_draw(&c, ICON_HOME, 0, 0, 12);
    CHECK(px[5 * 64 + 5] == 0xff0000ffu); /* the small one is enough for 12 pixels */
    icon_draw(&c, ICON_HOME, 0, 0, 40);
    CHECK(px[20 * 64 + 20] == 0xff00ff00u); /* past it: the next that is large enough */
    icon_draw(&c, ICON_HOME, 0, 0, 64);
    CHECK(px[60 * 64 + 60] == 0xff00ff00u);
    icon_use_picture(ICON_HOME, NULL);
    memset(px, 0, sizeof px);
    icon_draw(&c, ICON_HOME, 0, 0, 32);
    CHECK(px[16 * 64 + 16] != 0xff00ff00u && px[16 * 64 + 16] != 0xff0000ffu); /* taken away: the drawn mark again */
}

static void test_files_are_read_where_they_are(void) {
    static uint32_t px[32 * 32];
    struct canvas c = {px, 32, 32, 32};
    const char *tmp = getenv("TEST_TMPDIR") != NULL ? getenv("TEST_TMPDIR") : "/tmp";
    char dir[400];
    snprintf(dir, sizeof dir, "%s/rio-icons-test", tmp);
    (void)mkdir(dir, 0755);
    CHECK(icons_load(dir) == 0u); /* nothing there: nothing read, and the marks stay */
    put_file(dir, "32", "trash");
    put_file(dir, "64", "trash");
    put_file(dir, "32", "nothing-by-this-name");
    put_file(dir, "32", "folder");
    CHECK(icons_load(dir) == 4u); /* trash twice, folder once, and the Files program's icon is the folder's file too */
    CHECK(icons_load(dir) == 0u); /* read once */
    icon_draw(&c, ICON_TRASH, 0, 0, 32);
    CHECK(px[16 * 32 + 4] >> 24 == 0x80u && px[16 * 32 + 28] == 0u); /* its left half red at half alpha, its right half clear */
    CHECK(icons_load("/no/such/place") == 0u);
}

static void test_icons_have_names(void) {
    CHECK(icon_named("terminal") == ICON_TERMINAL && icon_named("Media") == ICON_MEDIA && icon_named("system-folder") == ICON_SYSTEM_FOLDER);
    CHECK(icon_named(NULL) == ICON_APP && icon_named("") == ICON_APP && icon_named("no such icon") == ICON_APP);
    CHECK(strcmp(icon_shortcut_name(ICON_FOLDER), "folder") == 0 && icon_shortcut_name(ICON_NONE)[0] == '\0' && icon_shortcut_name(ICON_COUNT)[0] == '\0');
    for (uint32_t which = 0; which < ICON_COUNT; which++) {
        CHECK(icon_shortcut_name((enum icon)which)[0] == '\0' || icon_named(icon_shortcut_name((enum icon)which)) == (enum icon)which);
    }
}

int main(void) {
    test_icons_have_names();
    test_the_picture_that_fits();
    test_files_are_read_where_they_are();
    return check_failures == 0 ? 0 : 1;
}
