/* The desktop's settings file (desktop_settings.h): read, written, and
 * handed bytes nobody should have written. */
#include "desktop_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); failures++; } } while (0)

static struct desktop_settings parse(const char *text) {
    size_t n = strlen(text);
    char *exact = malloc(n == 0 ? 1 : n); /* exactly n bytes: ASan catches a read past them */
    struct desktop_settings s;
    memcpy(exact, text, n);
    s = desktop_settings_parse(exact, n);
    free(exact);
    return s;
}

int main(void) {
    char out[DESKTOP_SETTINGS_BYTES];
    struct desktop_settings s = parse("clock=12\nveil=200\n");
    CHECK(s.clock12 && s.veil == 200);
    CHECK(desktop_settings_format(&s, out) == strlen("clock=12\nveil=200\nwallpaper=\ntheme=\n") && strcmp(out, "clock=12\nveil=200\nwallpaper=\ntheme=\n") == 0);
    s = parse("theme=winter\n");
    CHECK(strcmp(s.theme, "winter") == 0 && desktop_settings_format(&s, out) > 0 && strstr(out, "theme=winter\n") != NULL);
    s = parse("theme=winter\ntheme=Winter\n"); /* not lowercase letters: refused, the one before kept */
    CHECK(strcmp(s.theme, "winter") == 0);
    s = parse("theme=winter\ntheme=averyveryverylongword\n");
    CHECK(strcmp(s.theme, "winter") == 0);
    s = parse("theme=winter\ntheme=\n"); /* empty: none again */
    CHECK(s.theme[0] == '\0');
    s = parse("theme=../x\n");
    CHECK(s.theme[0] == '\0');
    s = parse("wallpaper=/usr/share/wallpapers/Dawn.jpg\nclock=12\n");
    CHECK(strcmp(s.wallpaper, "/usr/share/wallpapers/Dawn.jpg") == 0 && s.clock12);
    CHECK(desktop_settings_format(&s, out) > 0 && strstr(out, "wallpaper=/usr/share/wallpapers/Dawn.jpg\n") != NULL);
    s = desktop_settings_parse(out, strlen(out)); /* what is written reads back the same */
    CHECK(strcmp(s.wallpaper, "/usr/share/wallpapers/Dawn.jpg") == 0);
    s = parse("wallpaper=/a\nwallpaper=relative/path.png\n"); /* not from the root: refused, the one before kept */
    CHECK(strcmp(s.wallpaper, "/a") == 0);
    s = parse("wallpaper=/a\nwallpaper=/has\ttab\n");
    CHECK(strcmp(s.wallpaper, "/a") == 0);
    s = parse("wallpaper=/a\nwallpaper=\n"); /* empty: the desktop's own again */
    CHECK(s.wallpaper[0] == '\0');
    {
        char longpath[300];
        memset(longpath, 'x', sizeof longpath);
        memcpy(longpath, "wallpaper=/", 11);
        longpath[sizeof longpath - 1] = '\0';
        s = parse(longpath); /* longer than a path may be: refused whole, not cut */
        CHECK(s.wallpaper[0] == '\0');
    }
    s = parse("");
    CHECK(!s.clock12 && s.veil == DESKTOP_VEIL_DEFAULT);
    s = parse("veil=150"); /* no newline at the end */
    CHECK(s.veil == 150);
    s = parse("clock=13\nveil=999\nveil=-5\nveil=1e3\nveil=\n=7\nnonsense\nclock=24=12\nveil=00000200\n");
    CHECK(!s.clock12 && s.veil == DESKTOP_VEIL_DEFAULT); /* each refused, the defaults kept */
    s = parse("veil=119\nveil=236\nveil=235\n");
    CHECK(s.veil == 235);
    s = parse("\xff\xfe junk\nclock=12\n");
    CHECK(s.clock12);
    CHECK(desktop_leaving_parse("restart\n", 8) == DESKTOP_RESTARTING);
    CHECK(desktop_leaving_parse("poweroff", 8) == DESKTOP_SHUTTING_DOWN);
    CHECK(desktop_leaving_parse("restartx", 8) == DESKTOP_STAYING && desktop_leaving_parse("restar", 6) == DESKTOP_STAYING);
    CHECK(desktop_leaving_parse("", 0) == DESKTOP_STAYING && desktop_leaving_parse("halt\n", 5) == DESKTOP_STAYING);
    CHECK(desktop_leaving_parse("poweroff\njunk", 13) == DESKTOP_SHUTTING_DOWN);
    CHECK(desktop_leaving_parse("\xffpoweroff", 9) == DESKTOP_STAYING);
    srand(7);
    for (int round = 0; round < 20000; round++) {
        char junk[300];
        size_t n = (size_t)(rand() % (int)sizeof junk);
        for (size_t i = 0; i < n; i++) junk[i] = (char)("clokveil=0123456789\n\x00\xff"[rand() % 21]);
        char *exact = malloc(n == 0 ? 1 : n);
        memcpy(exact, junk, n);
        s = desktop_settings_parse(exact, n);
        free(exact);
        CHECK(s.veil >= DESKTOP_VEIL_MIN && s.veil <= DESKTOP_VEIL_MAX);
    }
    return failures != 0;
}
