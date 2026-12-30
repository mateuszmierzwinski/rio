#include "command.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pattern.h"

#define PATH_WORD_MAX 4096u

void command_init(struct command *c) {
    c->word = NULL, c->words = 0, c->bytes = 0, c->failed = false;
}

void command_free(struct command *c) {
    for (size_t i = 0; i < c->words; i++) {
        free(c->word[i]);
    }
    free(c->word);
    command_init(c);
}

bool command_add(struct command *c, const char *text) {
    size_t length = text != NULL ? strlen(text) + 1u : 0;
    char **grown;
    if (c->failed || length == 0 || c->words + 2u > COMMAND_WORDS_MAX || c->bytes + length > COMMAND_BYTES_MAX) {
        c->failed = true;
        return false;
    }
    grown = realloc(c->word, (c->words + 2u) * sizeof *grown);
    if (grown == NULL) {
        c->failed = true;
        return false;
    }
    c->word = grown;
    c->word[c->words] = malloc(length);
    c->word[c->words + 1u] = NULL;
    if (c->word[c->words] == NULL) {
        c->failed = true;
        return false;
    }
    memcpy(c->word[c->words++], text, length);
    c->bytes += length;
    return true;
}

bool command_path_word(const char *path, char *out, size_t room) {
    int made;
    if (path == NULL || path[0] == '\0') {
        return false;
    }
    made = snprintf(out, room, "%s%s", path[0] == '/' ? "" : "./", path);
    return made > 0 && (size_t)made < room;
}

/* `before` and the path as one word of the command. */
static bool add_path(struct command *c, const char *before, const char *path) {
    char word[PATH_WORD_MAX];
    size_t n = strlen(before);
    memcpy(word, before, n);
    if (n >= sizeof word || !command_path_word(path, word + n, sizeof word - n)) {
        c->failed = true;
        return false;
    }
    return command_add(c, word);
}

/* The words every command starts with. */
static bool begin(struct command *c, const char *tool, const char *const *words, size_t count) {
    command_init(c);
    (void)command_add(c, tool);
    for (size_t i = 0; i < count; i++) {
        (void)command_add(c, words[i]);
    }
    return !c->failed;
}

bool command_list(struct command *c, const char *tool, const char *archive) {
    static const char *const words[] = {"-cf", "-", "--format=mtree", "--options=!all,type,size,time,link"};
    return begin(c, tool, words, 4) && add_path(c, "@", archive);
}

bool command_names(struct command *c, const char *tool, const char *archive) {
    static const char *const words[] = {"-tf"};
    return begin(c, tool, words, 1) && add_path(c, "", archive);
}

/* "--exclude" and the pattern that is exactly this entry, for each entry left out. */
static bool add_exclusions(struct command *c, const char *const *leave, size_t count) {
    char pattern[PATTERN_MAX];
    for (size_t i = 0; i < count; i++) {
        if (!pattern_exactly(leave[i], pattern, sizeof pattern)) {
            c->failed = true;
        }
        (void)command_add(c, "--exclude");
        (void)command_add(c, pattern);
    }
    return !c->failed;
}

/* "--" and the pattern of each entry wanted; nothing at all when everything is. */
static bool add_inclusions(struct command *c, const char *const *only, size_t count) {
    char pattern[PATTERN_MAX];
    if (count != 0) {
        (void)command_add(c, "--");
    }
    for (size_t i = 0; i < count; i++) {
        if (!pattern_with_inside(only[i], pattern, sizeof pattern)) {
            c->failed = true;
        }
        (void)command_add(c, pattern);
    }
    return !c->failed;
}

bool command_extract(struct command *c, const char *tool, const struct command_extract *what) {
    static const char *const first[] = {"-xf"};
    static const char *const options[] = {"--no-same-owner", "--no-same-permissions", "-v"};
    if (!begin(c, tool, first, 1) || !add_path(c, "", what->archive)) {
        return false;
    }
    (void)command_add(c, "-C");
    (void)add_path(c, "", what->folder);
    for (size_t i = 0; i < sizeof options / sizeof options[0]; i++) {
        (void)command_add(c, options[i]);
    }
    if (what->keep) {
        (void)command_add(c, "-k");
    }
    return add_exclusions(c, what->leave, what->leaves) && add_inclusions(c, what->only, what->onlys);
}

/* A name to pack as a word: with "./" before it when bsdtar would read it as an option or as an archive to copy. */
static bool add_name(struct command *c, const char *name) {
    char word[PATH_WORD_MAX];
    bool guarded = name != NULL && (name[0] == '-' || name[0] == '@');
    int made = name != NULL && name[0] != '\0' ? snprintf(word, sizeof word, "%s%s", guarded ? "./" : "", name) : -1;
    if (made <= 0 || (size_t)made >= sizeof word || strchr(name, '/') != NULL) {
        c->failed = true;
        return false;
    }
    return command_add(c, word);
}

bool command_create(struct command *c, const char *tool, const char *out, const char *parent, const char *const *names,
                    size_t count) {
    static const char *const first[] = {"-a", "-cf"};
    if (!begin(c, tool, first, 2) || count == 0 || !add_path(c, "", out)) {
        c->failed = true;
        return false;
    }
    (void)command_add(c, "-C");
    (void)add_path(c, "", parent);
    (void)command_add(c, "-v");
    (void)command_add(c, "--");
    for (size_t i = 0; i < count; i++) {
        (void)add_name(c, names[i]);
    }
    return !c->failed;
}

bool command_unpack(struct command *c, const char *tool, const char *file) {
    return begin(c, tool, NULL, 0) && add_path(c, "", file);
}
