#include "shotargs.h"

#include <stdio.h>
#include <string.h>

static const char *const mode_words[SHOT_MODES] = {"screen", "region", "window"};

bool shot_mode_parse(const char *word, enum shot_mode *mode) {
    for (int m = 0; word != NULL && m < SHOT_MODES; m++) {
        if (strcmp(word, mode_words[m]) == 0) {
            *mode = (enum shot_mode)m;
            return true;
        }
    }
    return false;
}

const char *shot_mode_word(enum shot_mode mode) {
    return mode_words[mode == SHOT_REGION || mode == SHOT_WINDOW ? mode : SHOT_SCREEN];
}

bool shot_delay_parse(const char *word, int32_t *seconds) {
    size_t digits = word != NULL ? strlen(word) : 0;
    int32_t value = 0;
    if (digits < 1 || digits > 2) {
        return false;
    }
    for (size_t i = 0; i < digits; i++) {
        if (word[i] < '0' || word[i] > '9') {
            return false;
        }
        value = value * 10 + (word[i] - '0');
    }
    if (value > SHOT_DELAY_MAX) {
        return false;
    }
    *seconds = value;
    return true;
}

/* One option at argv[*at], its value taken too when it has one. False for a word that is no option, or a bad value. */
static bool option(int argc, char *const argv[], int *at, struct shot_args *out) {
    const char *word = argv[*at], *value = *at + 1 < argc ? argv[*at + 1] : NULL;
    if (strcmp(word, "-show") == 0) {
        out->show = true;
        return true;
    }
    *at += 1; /* the two others have a value */
    if (strcmp(word, "-take") == 0) {
        out->take = true;
        return shot_mode_parse(value, &out->mode);
    }
    return strcmp(word, "-delay") == 0 && shot_delay_parse(value, &out->delay);
}

bool shot_args_parse(int argc, char *const argv[], struct shot_args *out) {
    struct shot_args read = {false, SHOT_SCREEN, 0, false};
    bool delayed = false;
    for (int at = 1; at < argc; at++) {
        delayed = delayed || (argv[at] != NULL && strcmp(argv[at], "-delay") == 0);
        if (argv[at] == NULL || !option(argc, argv, &at, &read)) {
            return false;
        }
    }
    if (!read.take && (read.show || delayed)) {
        return false;
    }
    *out = read;
    return true;
}

bool shot_command(const struct shot_args *args, const char *self, char delay_text[SHOT_DELAY_TEXT],
                  const char *argv[SHOT_ARGV]) {
    if (args->delay < 0 || args->delay > SHOT_DELAY_MAX) {
        return false;
    }
    snprintf(delay_text, SHOT_DELAY_TEXT, "%d", (int)args->delay);
    argv[0] = self, argv[1] = "-take", argv[2] = shot_mode_word(args->mode);
    argv[3] = "-delay", argv[4] = delay_text, argv[5] = "-show", argv[6] = NULL;
    return true;
}
