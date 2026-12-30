/* A stand-in for bsdtar that the tests run, so that none needs the real
 * tool on the host. The "archive" it is given is a script: after the first
 * line (the bytes that make it look like a zip), each line is
 *
 *   M text    a line of the mtree listing (the list command prints these)
 *   T text    a line of bsdtar -t (the names command prints these)
 *   X text    a line written on standard error while extracting
 *   E word n  the command `word` (list, names, extract) ends with code n
 *   S word    the command `word` never ends by itself (until it is killed)
 *
 * Extracting also writes the words it was run with, one a line, into
 * "<archive>.words", so a test can see exactly what was asked. Making an
 * archive (-a -cf OUT) writes "made" into OUT and "a NAME" for each name. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LINE 8192

static const char *word_after(int argc, char **argv, const char *flag) {
    for (int i = 1; i + 1 < argc; i++) {
        if (strcmp(argv[i], flag) == 0) {
            return argv[i + 1];
        }
    }
    return NULL;
}

static int has_word(int argc, char **argv, const char *word) {
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], word) == 0) {
            return 1;
        }
    }
    return 0;
}

/* Plays the script for one command: prints the lines marked `mark` to `out`; the code the script gives the command. */
static int play(const char *archive, char mark, FILE *out, const char *command) {
    char line[LINE], word[32];
    int code = 0, n;
    FILE *script = fopen(archive, "r");
    if (script == NULL) {
        fprintf(stderr, "fake_bsdtar: %s: cannot be opened\n", archive);
        return 1;
    }
    while (fgets(line, sizeof line, script) != NULL) {
        if (line[0] == mark && line[1] == ' ') {
            fputs(line + 2, out);
            fflush(out);
        } else if (sscanf(line, "E %31s %d", word, &n) == 2 && strcmp(word, command) == 0) {
            code = n;
        } else if (sscanf(line, "S %31s", word) == 1 && strcmp(word, command) == 0) {
            fflush(NULL);
            pause();
        }
    }
    fclose(script);
    return code;
}

static void keep_the_words(const char *archive, int argc, char **argv) {
    char path[LINE];
    FILE *words;
    snprintf(path, sizeof path, "%s.words", archive);
    words = fopen(path, "w");
    for (int i = 0; words != NULL && i < argc; i++) {
        fprintf(words, "%s\n", argv[i]);
    }
    if (words != NULL) {
        fclose(words);
    }
}

static int make(int argc, char **argv) {
    const char *out = word_after(argc, argv, "-cf");
    FILE *made = out != NULL ? fopen(out, "w") : NULL;
    int names = 0;
    if (made == NULL) {
        return 1;
    }
    fputs("made\n", made);
    fclose(made);
    for (int i = 1; i < argc; i++) {
        if (names) {
            fprintf(stderr, "a %s\n", argv[i]);
        }
        names = names || strcmp(argv[i], "--") == 0;
    }
    return 0;
}

int main(int argc, char **argv) {
    const char *archive;
    if (has_word(argc, argv, "-a")) {
        return make(argc, argv);
    }
    if (has_word(argc, argv, "--format=mtree") && argc > 1 && argv[argc - 1][0] == '@') {
        return play(argv[argc - 1] + 1, 'M', stdout, "list");
    }
    archive = word_after(argc, argv, "-tf");
    if (archive != NULL) {
        return play(archive, 'T', stdout, "names");
    }
    archive = word_after(argc, argv, "-xf");
    if (archive != NULL) {
        keep_the_words(archive, argc, argv);
        return play(archive, 'X', stderr, "extract");
    }
    fprintf(stderr, "fake_bsdtar: words it does not know\n");
    return 2;
}
