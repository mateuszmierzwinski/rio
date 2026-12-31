/* shortcut_test — a shortcut file's text read, written and turned into argv. */
#include "shortcut.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int failures;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
            failures++; \
        } \
    } while (0)

static void test_which_files_are_shortcuts(void) {
    CHECK(shortcut_is("Paint.lnk") && shortcut_is("a.LNK") && shortcut_is("two words.Lnk"));
    CHECK(!shortcut_is(".lnk") && !shortcut_is("Paint") && !shortcut_is("Paint.lnk.txt") && !shortcut_is(""));
}

static void test_a_file_is_read(void) {
    struct shortcut s, again;
    CHECK(shortcut_parse("[Shortcut]\nName=Sound Recorder\nTarget=/usr/bin/rio-recorder\nArguments=-open a.wav\nIcon=media\n",
                         "rec.lnk", &s));
    CHECK(strcmp(s.name, "Sound Recorder") == 0 && strcmp(s.target, "/usr/bin/rio-recorder") == 0);
    CHECK(strcmp(s.arguments, "-open a.wav") == 0 && strcmp(s.icon, "media") == 0);
    CHECK(shortcut_parse("target=  /bin/x  \r\nwhatever\n\nICON=app", "My Tool.lnk", &s)); /* keys in any case, no header, CRLF */
    CHECK(strcmp(s.target, "/bin/x") == 0 && strcmp(s.name, "My Tool") == 0 && strcmp(s.icon, "app") == 0);
    CHECK(shortcut_parse("Target=/bin/x", "My Tool.lnk", &again) && shortcut_parse("Target=/bin/x", "My Tool.lnk", &s) &&
          memcmp(&s, &again, sizeof s) == 0);
}

static void test_what_is_not_a_shortcut(void) {
    struct shortcut s;
    char long_text[400];
    CHECK(!shortcut_parse("", "a.lnk", &s) && strcmp(s.name, "a") == 0);
    CHECK(!shortcut_parse("Name=Nothing to start\n", "a.lnk", &s));
    CHECK(!shortcut_parse("Target=\n", NULL, &s) && s.name[0] == '\0');
    memset(long_text, 'x', sizeof long_text);
    memcpy(long_text, "Target=/", 8);
    long_text[sizeof long_text - 1u] = '\0';
    CHECK(shortcut_parse(long_text, "a.lnk", &s) && strlen(s.target) == SHORTCUT_TARGET - 1u); /* cut, never past its room */
}

static void test_the_text_comes_back_the_same(void) {
    struct shortcut s, back;
    char text[SHORTCUT_TEXT], small[16];
    CHECK(shortcut_parse("Name=A b\nTarget=/usr/bin/t\nArguments=-x \"one two\"\nIcon=folder\n", NULL, &s));
    CHECK(shortcut_text(&s, text, sizeof text) != 0 && shortcut_parse(text, NULL, &back) && memcmp(&s, &back, sizeof s) == 0);
    CHECK(shortcut_text(&s, small, sizeof small) == 0);
}

static void test_arguments_become_argv(void) {
    struct shortcut s;
    char parts[SHORTCUT_ARGUMENTS];
    const char *argv[SHORTCUT_ARGV + 2u];
    CHECK(shortcut_parse("Target=/usr/bin/t\nArguments=-open  \"/root/My song.wav\" -q\n", NULL, &s));
    CHECK(shortcut_argv(&s, parts, argv) == 4 && strcmp(argv[0], "/usr/bin/t") == 0 && strcmp(argv[1], "-open") == 0);
    CHECK(strcmp(argv[2], "/root/My song.wav") == 0 && strcmp(argv[3], "-q") == 0 && argv[4] == NULL);
    CHECK(shortcut_parse("Target=/usr/bin/t\n", NULL, &s) && shortcut_argv(&s, parts, argv) == 1 && argv[1] == NULL);
    CHECK(shortcut_parse("Target=/usr/bin/t\nArguments=1 2 3 4 5 6 7 8 9 10 11\n", NULL, &s));
    CHECK(shortcut_argv(&s, parts, argv) == SHORTCUT_ARGV + 1u && argv[SHORTCUT_ARGV + 1u] == NULL && strcmp(argv[SHORTCUT_ARGV], "8") == 0);
    CHECK(shortcut_parse("Target=/usr/bin/t\nArguments=\"never closed\n", NULL, &s) && shortcut_argv(&s, parts, argv) == 2 &&
          strcmp(argv[1], "never closed") == 0);
    memset(&s, 0, sizeof s);
    CHECK(shortcut_argv(&s, parts, argv) == 0 && argv[0] == NULL);
}

static void test_a_file_written_and_read(void) {
    struct shortcut s, back;
    char path[128], big[128];
    FILE *f;
    snprintf(path, sizeof path, "%s/t.lnk", getenv("TEST_TMPDIR") != NULL ? getenv("TEST_TMPDIR") : "/tmp");
    CHECK(shortcut_parse("Name=T\nTarget=/usr/bin/t\n", NULL, &s) && shortcut_write(path, &s) == 0);
    CHECK(shortcut_read(path, &back) == 0 && memcmp(&s, &back, sizeof s) == 0);
    CHECK(shortcut_read("/no/such/place.lnk", &back) == -1);
    snprintf(big, sizeof big, "%s/big.lnk", getenv("TEST_TMPDIR") != NULL ? getenv("TEST_TMPDIR") : "/tmp");
    f = fopen(big, "w");
    for (int i = 0; f != NULL && i < 100; i++) {
        fputs("Target=/usr/bin/t\n", f);
    }
    if (f != NULL) {
        fclose(f);
    }
    CHECK(shortcut_read(big, &back) == -1); /* longer than a shortcut is: not one */
    CHECK(shortcut_write("/no/such/place.lnk", &s) == -1);
}

int main(void) {
    test_which_files_are_shortcuts();
    test_a_file_is_read();
    test_what_is_not_a_shortcut();
    test_the_text_comes_back_the_same();
    test_arguments_become_argv();
    test_a_file_written_and_read();
    printf(failures == 0 ? "shortcut_test: ok\n" : "shortcut_test: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
