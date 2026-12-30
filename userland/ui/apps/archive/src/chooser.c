#include "chooser.h"

#include <string.h>

#include "runner.h"
#include "tools.h"

#define WORDS 8

/* What the chooser has written so far. */
struct answer {
    char *text;
    size_t have, room;
};

static void take_answer(void *ctx, const char *bytes, size_t n) {
    struct answer *a = ctx;
    size_t fits = a->have + 1u < a->room ? a->room - 1u - a->have : 0;
    if (n > fits) {
        n = fits;
    }
    memcpy(a->text + a->have, bytes, n);
    a->have += n;
}

/* The chooser run with these words and waited for: its first line of output into `path`. False when that is no path. */
static bool ask(char *const words[], char *path, size_t room) {
    struct answer answer = {path, 0, room};
    const struct runner_sink sink = {take_answer, NULL, &answer};
    struct runner run;
    if (room == 0 || runner_start(&run, words, -1) != 0) {
        return false;
    }
    while (runner_step(&run, 200, &sink)) {
    }
    path[answer.have] = '\0';
    path[strcspn(path, "\n")] = '\0';
    return runner_code(&run) == 0 && path[0] == '/';
}

bool chooser_open(const char *folder, char *path, size_t room) {
    char *words[WORDS] = {TOOLS_FILES, "-choose", "open", (char *)folder, NULL};
    return ask(words, path, room);
}

bool chooser_folder(const char *folder, char *path, size_t room) {
    char *words[WORDS] = {TOOLS_FILES, "-choose", "folder", (char *)folder, NULL};
    return ask(words, path, room);
}

bool chooser_save(const char *folder, const char *name, char *path, size_t room) {
    char *words[WORDS] = {TOOLS_FILES, "-choose", "save", "-name", (char *)name, (char *)folder, NULL};
    return ask(words, path, room);
}
