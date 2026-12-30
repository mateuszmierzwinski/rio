#include "args.h"

#include <stddef.h>
#include <string.h>

#include "kind.h"

/* Whether every one of the words is a path that says something. */
static bool none_empty(char *const *word, int count) {
    for (int i = 0; i < count; i++) {
        if (word[i] == NULL || word[i][0] == '\0') {
            return false;
        }
    }
    return true;
}

/* The words after the options: `first` is the first of them. One file for a window or an extraction. */
static bool take_one_file(int argc, char *const argv[], int first, struct args *out) {
    if (argc - first != 1 || !none_empty(argv + first, 1)) {
        return false;
    }
    out->file = argv[first];
    return true;
}

/* -compress: the kind, then at least one path. */
static bool take_compress(int argc, char *const argv[], struct args *out) {
    int first = 3;
    out->suffix = argc > 2 ? kind_suffix_of_word(argv[2]) : NULL;
    if (out->suffix != NULL && argc > first && strcmp(argv[first], "--") == 0) {
        first++;
    }
    out->path = argv + first, out->paths = argc - first;
    return out->suffix != NULL && out->paths > 0 && none_empty(out->path, out->paths);
}

bool args_parse(int argc, char *const argv[], struct args *out) {
    const char *first = argc > 1 ? argv[1] : NULL;
    *out = (struct args){.mode = ARGS_WINDOW};
    if (argc <= 1 || argv == NULL) {
        return argc <= 1;
    }
    if (first == NULL) {
        return false;
    }
    if (strcmp(first, "-compress") == 0) {
        out->mode = ARGS_COMPRESS;
        return take_compress(argc, argv, out);
    }
    if (strcmp(first, "-extract-here") == 0) {
        out->mode = ARGS_EXTRACT_HERE;
        return take_one_file(argc, argv, argc > 2 && strcmp(argv[2], "--") == 0 ? 3 : 2, out);
    }
    out->mode = ARGS_OPEN;
    if (strcmp(first, "--") == 0) {
        return take_one_file(argc, argv, 2, out);
    }
    return first[0] != '-' && take_one_file(argc, argv, 1, out);
}
