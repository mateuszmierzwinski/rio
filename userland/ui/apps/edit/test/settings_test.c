/* settings: what is kept between runs read from text however it was edited, written as text, and kept in a file in the test's own temporary folder. */
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check.h"
#include "settings.h"

static char folder[512];

static bool same(struct settings a, struct settings b) {
    return a.line_numbers == b.line_numbers && a.word_wrap == b.word_wrap && a.indent_with_spaces == b.indent_with_spaces &&
           a.markdown_preview == b.markdown_preview;
}

static struct settings parsed(const char *text) {
    struct settings s = settings_default();
    settings_parse(&s, text, strlen(text));
    return s;
}

static void test_defaults(void) {
    struct settings s = settings_default();
    CHECK(s.line_numbers && s.word_wrap && !s.indent_with_spaces && !s.markdown_preview);
    CHECK(same(parsed(""), s)); /* what the text does not say is the default */
}

static void test_text_is_read(void) {
    struct settings s = parsed("line_numbers=off\nword_wrap=off\nindent_with_spaces=on\nmarkdown_preview=on\n");
    CHECK(!s.line_numbers && !s.word_wrap && s.indent_with_spaces && s.markdown_preview);
    s = parsed("word_wrap=off"); /* a last line with no end */
    CHECK(!s.word_wrap && s.line_numbers);
    s = parsed("word_wrap=off\r\nindent_with_spaces=on\r\n"); /* edited where lines end in CR LF */
    CHECK(!s.word_wrap && s.indent_with_spaces);
    s = parsed("word_wrap=off\nword_wrap=on\n"); /* said twice: the last word holds */
    CHECK(s.word_wrap);
}

static void test_text_that_says_nothing_changes_nothing(void) {
    struct settings s = settings_default();
    CHECK(same(parsed("word_wrap=maybe\nline_numbers=\nline_numbers\n=off\nword_wrap = off\n WORD_WRAP=off\nunknown=on\n"), s));
    CHECK(same(parsed("word_wrap=offf\nword_wrap=of\nword_wrapx=off\nword_wra=off\n#word_wrap=off\n\n\n===\n"), s));
    CHECK(same(parsed("\xff\xfe=on\n\x01\x02\x03"), s));
    settings_parse(&s, "word_wrap=off\n\0line_numbers=off\n", 31); /* a NUL in it: the line it is in says nothing known */
    CHECK(!s.word_wrap && s.line_numbers);
}

static void test_no_more_than_the_room_is_read(void) {
    static char text[4096];
    struct settings s = settings_default();
    memset(text, '\n', sizeof text);
    memcpy(text + SETTINGS_TEXT + 10u, "word_wrap=off\n", 14); /* past what is read */
    memcpy(text + 3, "line_numbers=off\n", 17);
    settings_parse(&s, text, sizeof text);
    CHECK(!s.line_numbers && s.word_wrap);
    memset(text, 'x', sizeof text); /* one line with no end, longer than the room */
    settings_parse(&s, text, sizeof text);
    CHECK(!s.line_numbers && s.word_wrap);
}

static void test_text_is_written_and_read_back(void) {
    struct settings s = {.line_numbers = false, .word_wrap = true, .indent_with_spaces = true, .markdown_preview = false}, back = settings_default();
    char text[SETTINGS_TEXT], tight[10];
    size_t n = settings_format(&s, text, sizeof text);
    CHECK(n == strlen(text) && n < SETTINGS_TEXT);
    CHECK(strcmp(text, "line_numbers=off\nword_wrap=on\nindent_with_spaces=on\nmarkdown_preview=off\n") == 0);
    settings_parse(&back, text, n);
    CHECK(same(back, s));
    CHECK(settings_format(&s, tight, sizeof tight) == n && strlen(tight) < sizeof tight); /* too little room: the count it needs, and no byte past it */
    CHECK(settings_format(&s, NULL, 0) == n);
}

static void test_the_path(void) {
    char path[SETTINGS_PATH], huge[SETTINGS_PATH + 8u];
    CHECK(settings_path("/root", path) && strcmp(path, "/root/.config/rio/notepad.conf") == 0);
    memset(huge, 'a', sizeof huge - 1u);
    huge[0] = '/', huge[sizeof huge - 1u] = '\0';
    CHECK(!settings_path(huge, path)); /* a home too long to hold it */
}

static void test_the_file_is_kept_and_found_again(void) {
    char path[SETTINGS_PATH];
    struct settings s = {.line_numbers = true, .word_wrap = false, .indent_with_spaces = true, .markdown_preview = true};
    struct stat st;
    FILE *f;
    CHECK(settings_path(folder, path));
    CHECK(same(settings_load(path), settings_default())); /* no file yet: the defaults */
    CHECK(settings_save(path, &s));                       /* its folders are made */
    CHECK(same(settings_load(path), s) && stat(path, &st) == 0 && S_ISREG(st.st_mode));
    s.word_wrap = true;
    CHECK(settings_save(path, &s) && same(settings_load(path), s)); /* written over */
    f = fopen(path, "wb"); /* a file that is not text: the defaults, and it is not touched */
    CHECK(f != NULL && fwrite("\0\xff\xfe", 1, 3, f) == 3 && fclose(f) == 0);
    CHECK(same(settings_load(path), settings_default()));
    CHECK(!settings_save("/proc/no-such-folder/notepad.conf", &s)); /* where nothing can be written */
}

int main(void) {
    const char *tmp = getenv("TEST_TMPDIR");
    snprintf(folder, sizeof folder, "%s/rio-edit-settings-test.%u", tmp != NULL ? tmp : "/tmp", (unsigned)getpid());
    if (mkdir(folder, 0700) != 0) {
        perror(folder);
        return 1;
    }
    test_defaults();
    test_text_is_read();
    test_text_that_says_nothing_changes_nothing();
    test_no_more_than_the_room_is_read();
    test_text_is_written_and_read_back();
    test_the_path();
    test_the_file_is_kept_and_found_again();
    return CHECKS_DONE();
}
