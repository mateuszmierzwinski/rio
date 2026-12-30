#include <string.h>

#include "args.h"
#include "check.h"

#define COUNT(words) ((int)(sizeof(words) / sizeof((words)[0])))

static void test_the_window(void) {
    char *none[] = {"rio-archive"}, *file[] = {"rio-archive", "a.zip"}, *dashed[] = {"rio-archive", "--", "-odd.zip"};
    struct args args;
    CHECK(args_parse(1, none, &args) && args.mode == ARGS_WINDOW && args.file == NULL);
    CHECK(args_parse(0, NULL, &args) && args.mode == ARGS_WINDOW);
    CHECK(args_parse(2, file, &args) && args.mode == ARGS_OPEN && strcmp(args.file, "a.zip") == 0);
    CHECK(args_parse(3, dashed, &args) && args.mode == ARGS_OPEN && strcmp(args.file, "-odd.zip") == 0);
}

static void test_extract_here(void) {
    char *plain[] = {"rio-archive", "-extract-here", "/x/a.tar.gz"}, *dashed[] = {"rio-archive", "-extract-here", "--", "-a.zip"};
    struct args args;
    CHECK(args_parse(3, plain, &args) && args.mode == ARGS_EXTRACT_HERE && strcmp(args.file, "/x/a.tar.gz") == 0);
    CHECK(args_parse(4, dashed, &args) && args.mode == ARGS_EXTRACT_HERE && strcmp(args.file, "-a.zip") == 0);
}

static void test_compress(void) {
    char *one[] = {"rio-archive", "-compress", "zip", "/home/photos"};
    char *several[] = {"rio-archive", "-compress", "tar.xz", "--", "-a", "b", "c"};
    struct args args;
    CHECK(args_parse(4, one, &args) && args.mode == ARGS_COMPRESS && strcmp(args.suffix, ".zip") == 0 && args.paths == 1);
    CHECK(strcmp(args.path[0], "/home/photos") == 0);
    CHECK(args_parse(7, several, &args) && strcmp(args.suffix, ".tar.xz") == 0 && args.paths == 3 && strcmp(args.path[0], "-a") == 0);
}

static void test_refused_command_lines(void) {
    char *unknown[] = {"rio-archive", "-delete", "a.zip"}, *two[] = {"rio-archive", "a.zip", "b.zip"};
    char *no_file[] = {"rio-archive", "-extract-here"}, *two_here[] = {"rio-archive", "-extract-here", "a", "b"};
    char *no_kind[] = {"rio-archive", "-compress"}, *bad_kind[] = {"rio-archive", "-compress", "rar", "a"};
    char *no_paths[] = {"rio-archive", "-compress", "zip"}, *only_dashes[] = {"rio-archive", "-compress", "zip", "--"};
    char *empty[] = {"rio-archive", ""}, *empty_path[] = {"rio-archive", "-compress", "zip", "a", ""};
    char *null_word[] = {"rio-archive", NULL}, *help[] = {"rio-archive", "-help"}, *dashes[] = {"rio-archive", "--"};
    struct args args;
    CHECK(!args_parse(COUNT(unknown), unknown, &args) && !args_parse(COUNT(two), two, &args));
    CHECK(!args_parse(COUNT(no_file), no_file, &args) && !args_parse(COUNT(two_here), two_here, &args));
    CHECK(!args_parse(COUNT(no_kind), no_kind, &args) && !args_parse(COUNT(bad_kind), bad_kind, &args));
    CHECK(!args_parse(COUNT(no_paths), no_paths, &args) && !args_parse(COUNT(only_dashes), only_dashes, &args));
    CHECK(!args_parse(COUNT(empty), empty, &args) && !args_parse(COUNT(empty_path), empty_path, &args));
    CHECK(!args_parse(COUNT(null_word), null_word, &args) && !args_parse(COUNT(help), help, &args));
    CHECK(!args_parse(COUNT(dashes), dashes, &args));
}

int main(void) {
    RUN(test_the_window);
    RUN(test_extract_here);
    RUN(test_compress);
    RUN(test_refused_command_lines);
    return check_failures != 0;
}
