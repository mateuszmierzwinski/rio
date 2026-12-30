#include <stdio.h>
#include <string.h>

#include "check.h"
#include "command.h"

/* Whether the command is exactly these words, with the NULL after them. */
static bool is(const struct command *c, const char *const *words, size_t count) {
    if (c->failed || c->words != count || c->word[count] != NULL) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (strcmp(c->word[i], words[i]) != 0) {
            fprintf(stderr, "  word %u: \"%s\", not \"%s\"\n", (unsigned)i, c->word[i], words[i]);
            return false;
        }
    }
    return true;
}

static void test_list_and_names(void) {
    static const char *const list[] = {"/usr/bin/bsdtar", "-cf", "-", "--format=mtree", "--options=!all,type,size,time,link", "@/a/b.zip"};
    static const char *const relative[] = {"/usr/bin/bsdtar", "-cf", "-", "--format=mtree", "--options=!all,type,size,time,link", "@./-.zip"};
    static const char *const names[] = {"/usr/bin/bsdtar", "-tf", "/a/b.zip"};
    struct command c;
    CHECK(command_list(&c, "/usr/bin/bsdtar", "/a/b.zip") && is(&c, list, 6));
    command_free(&c);
    CHECK(command_list(&c, "/usr/bin/bsdtar", "-.zip") && is(&c, relative, 6));
    command_free(&c);
    CHECK(command_names(&c, "/usr/bin/bsdtar", "/a/b.zip") && is(&c, names, 3));
    command_free(&c);
    CHECK(!command_list(&c, "/usr/bin/bsdtar", "") && c.failed);
    command_free(&c);
    CHECK(!command_names(&c, "/usr/bin/bsdtar", NULL) && c.failed);
    command_free(&c);
}

static void test_extract_everything(void) {
    static const char *const words[] = {"T", "-xf", "/a.zip", "-C", "/out", "--no-same-owner", "--no-same-permissions", "-v", "-k"};
    const struct command_extract what = {.archive = "/a.zip", .folder = "/out", .keep = true};
    struct command c;
    CHECK(command_extract(&c, "T", &what) && is(&c, words, 9));
    for (size_t i = 0; i < c.words; i++) {
        CHECK(strcmp(c.word[i], "-P") != 0);
    }
    command_free(&c);
}

static void test_extract_some_and_leave_some(void) {
    static const char *const only[] = {"dir one", "-dash", "star*.txt"}, *const leave[] = {"abs", "a[1]"};
    static const char *const words[] = {"T", "-xf", "/a.zip", "-C", "/out", "--no-same-owner", "--no-same-permissions", "-v",
                                        "--exclude", "^abs$", "--exclude", "^a\\[1\\]$", "--", "./dir one", "./-dash", "./star\\*.txt"};
    const struct command_extract what = {.archive = "/a.zip", .folder = "/out", .only = only, .onlys = 3, .leave = leave, .leaves = 2};
    struct command c;
    CHECK(command_extract(&c, "T", &what) && is(&c, words, 16));
    command_free(&c);
}

static void test_extract_refuses_what_it_cannot_say(void) {
    static const char *const empty[] = {""};
    struct command_extract what = {.archive = "/a.zip", .folder = "/out", .only = empty, .onlys = 1};
    struct command c;
    CHECK(!command_extract(&c, "T", &what) && c.failed);
    command_free(&c);
    what = (struct command_extract){.archive = "/a.zip", .folder = "", .keep = true};
    CHECK(!command_extract(&c, "T", &what) && c.failed);
    command_free(&c);
}

static void test_create(void) {
    static const char *const names[] = {"photos", "-rf", "@list", "plain.txt"};
    static const char *const words[] = {"T", "-a", "-cf", "/home/Archive.tar.gz", "-C", "/home", "-v", "--", "photos", "./-rf", "./@list", "plain.txt"};
    static const char *const nested[] = {"a/b"};
    struct command c;
    CHECK(command_create(&c, "T", "/home/Archive.tar.gz", "/home", names, 4) && is(&c, words, 12));
    command_free(&c);
    CHECK(!command_create(&c, "T", "/home/x.zip", "/home", names, 0));
    command_free(&c);
    CHECK(!command_create(&c, "T", "/home/x.zip", "/home", nested, 1));
    command_free(&c);
}

static void test_unpack(void) {
    static const char *const words[] = {"/usr/bin/bsdcat", "/a/notes.txt.gz"}, *const dashed[] = {"/usr/bin/bsdcat", "./-x.gz"};
    struct command c;
    CHECK(command_unpack(&c, "/usr/bin/bsdcat", "/a/notes.txt.gz") && is(&c, words, 2));
    command_free(&c);
    CHECK(command_unpack(&c, "/usr/bin/bsdcat", "-x.gz") && is(&c, dashed, 2));
    command_free(&c);
}

static void test_path_words(void) {
    char out[16];
    CHECK(command_path_word("/a", out, sizeof out) && strcmp(out, "/a") == 0);
    CHECK(command_path_word("-", out, sizeof out) && strcmp(out, "./-") == 0);
    CHECK(command_path_word("--help", out, sizeof out) && strcmp(out, "./--help") == 0);
    CHECK(!command_path_word("", out, sizeof out) && !command_path_word(NULL, out, sizeof out));
    CHECK(!command_path_word("/a-path-too-long-for-it", out, sizeof out));
}

static void test_the_bounds(void) {
    static char big[COMMAND_BYTES_MAX];
    struct command c;
    size_t added = 0;
    command_init(&c);
    while (command_add(&c, "word")) {
        added++;
    }
    CHECK(c.failed && added == COMMAND_WORDS_MAX - 1u && c.word[c.words] == NULL);
    CHECK(!command_add(&c, "more"));
    command_free(&c);
    memset(big, 'b', sizeof big - 1u);
    command_init(&c);
    CHECK(command_add(&c, "tool") && !command_add(&c, big) && c.failed);
    command_free(&c);
    command_init(&c);
    CHECK(!command_add(&c, NULL) && c.failed);
    command_free(&c);
}

int main(void) {
    RUN(test_list_and_names);
    RUN(test_extract_everything);
    RUN(test_extract_some_and_leave_some);
    RUN(test_extract_refuses_what_it_cannot_say);
    RUN(test_create);
    RUN(test_unpack);
    RUN(test_path_words);
    RUN(test_the_bounds);
    return check_failures != 0;
}
