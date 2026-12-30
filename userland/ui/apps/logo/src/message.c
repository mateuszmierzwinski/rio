#include "message.h"

#include <stdio.h>
#include <string.h>

/* In a sentence {w} is the word the mistake is about and {x} a line to try. */
static const char *const classic[LOGO_ERRORS] = {
    [LOGO_E_TEXT_TOO_LONG] = "This program is too long for me. Can you make it shorter?",
    [LOGO_E_WORD_TOO_LONG] = "The word {w}... is too long. A word can have up to 32 letters.",
    [LOGO_E_STRAY_BYTE] = "I can't read the sign {w} here.",
    [LOGO_E_NUMBER_WITH_LETTERS] = "{w} begins like a number but has letters in it. Is a space missing?",
    [LOGO_E_UNKNOWN_WORD] = "I don't know how to {w}.",
    [LOGO_E_MISSING_INPUT] = "{w} is missing something after it.",
    [LOGO_E_UNUSED_VALUE] = "You don't say what to do with {w}. Try: print {w}",
    [LOGO_E_NO_VALUE_FROM] = "{w} does not give a value back, so it can't be used here.",
    [LOGO_E_MISSING_OPEN] = "{w} needs square brackets [ ] after it.",
    [LOGO_E_MISSING_CLOSE] = "A [ is never closed. Add a ] where its part ends.",
    [LOGO_E_STRAY_CLOSE] = "There is a ] with no [ before it.",
    [LOGO_E_MISSING_PAREN] = "A ( is never closed. Add a ) after it.",
    [LOGO_E_TOO_NESTED] = "There are too many brackets inside brackets (more than 24).",
    [LOGO_E_TO_INSIDE] = "A new word can't be taught inside brackets or inside another to. Is an end missing?",
    [LOGO_E_TO_NO_NAME] = "to needs a name after it. Try: to square",
    [LOGO_E_TO_TAKEN] = "{w} is a word the turtle already knows. Pick another name.",
    [LOGO_E_TO_TWICE] = "{w} is taught twice. Keep only one of them.",
    [LOGO_E_MISSING_END] = "The new word {w} has no end. Write end on its last line.",
    [LOGO_E_STRAY_END] = "There is an end with no to before it.",
    [LOGO_E_TOO_MANY_PROCS] = "That is more new words than I can learn (64 at most).",
    [LOGO_E_TOO_MANY_PARAMS] = "{w} has too many inputs (8 at most).",
    [LOGO_E_TOO_MANY_NAMES] = "That is more names than I can remember (128 at most).",
    [LOGO_E_TOO_BIG] = "This program is too big for me. Can you make it shorter?",
    [LOGO_E_STOP_OUTSIDE] = "{w} only works inside a new word made with to.",
    [LOGO_E_MAKE_NAME] = "make needs a name with a quote before it. Try: make \"size 10",
    [LOGO_E_MISSING_SEMICOLON] = "A ; is missing after {w}.",
    [LOGO_E_UNKNOWN_NAME] = "I don't know the name {w}.",
    [LOGO_E_NAME_TWICE] = "The name {w} is made twice here.",
    [LOGO_E_BREAK_OUTSIDE] = "{w} only works inside a loop.",
    [LOGO_E_WRONG_COUNT] = "{w} got the wrong number of values.",
    [LOGO_E_NOT_IN_THIS_C] = "{w} is a part of C that the turtle does not use.",
    [LOGO_E_OPEN_STRING] = "A text in quotes is never closed, or is too long. Put a \" at its end.",
    [LOGO_E_OPEN_COMMENT] = "A comment that begins with /* is never closed. Put */ at its end.",
    [LOGO_E_UNEXPECTED] = "I did not expect {w} here.",
    [LOGO_E_NO_VALUE] = ":{w} has no value yet. Give it one first: make \"{w} 10",
    [LOGO_E_NOT_A_NUMBER] = "I need a number here, but I got the word {w}.",
    [LOGO_E_DIVIDE_BY_ZERO] = "I can't divide by zero. Nobody can!",
    [LOGO_E_BAD_NUMBER] = "That number does not work: it is too big, or it is the root of less than zero.",
    [LOGO_E_TOO_DEEP] = "{w} called itself too many times and never stopped. Does it know when to stop? Try: if :size < 5 [stop]",
    [LOGO_E_TOO_MANY_STEPS] = "I stopped: the program ran for a very long time. Is there a loop that never ends?",
    [LOGO_E_TOO_MANY_LINES] = "I stopped: the picture has more lines than I can keep. Clear the field and try again.",
    [LOGO_E_NO_OUTPUT] = "{w} did not give a value back. Use output in it.",
    [LOGO_E_BAD_COLOUR] = "I don't know the colour {w}. Try red, blue or green, or a number from 0 to 15.",
    [LOGO_E_TOO_MUCH_KEPT] = "The program got too tangled: there is too much to remember at once.",
    [LOGO_W_ASSIGN_IN_CONDITION] = "A hint: to compare two values write ==. I read the single = between ( ) as ==.",
};

/* Where the C-like style says it in other words; the rest is shared. */
static const char *const c_like[LOGO_ERRORS] = {
    [LOGO_E_UNKNOWN_WORD] = "I don't know the function {w}.",
    [LOGO_E_MISSING_INPUT] = "Something is missing after {w}.",
    [LOGO_E_UNUSED_VALUE] = "{w} stands alone and does nothing. Try: print({w});",
    [LOGO_E_MISSING_OPEN] = "{w} needs brackets after it.",
    [LOGO_E_MISSING_CLOSE] = "A { is never closed. Add a } where its part ends.",
    [LOGO_E_STRAY_CLOSE] = "There is a } with no { before it.",
    [LOGO_E_TO_INSIDE] = "The function {w} can't be written inside another function or inside a loop. Is a } missing?",
    [LOGO_E_TO_TWICE] = "The function {w} is written twice. Keep only one of them.",
    [LOGO_E_TOO_MANY_PROCS] = "That is more functions than I can learn (64 at most).",
    [LOGO_E_STOP_OUTSIDE] = "return only works inside a function.",
    [LOGO_E_NO_VALUE] = "{w} has no value yet.",
    [LOGO_E_TOO_DEEP] = "{w} called itself too many times and never stopped. Does it know when to stop? Try: if (size < 5) { return; }",
    [LOGO_E_NO_OUTPUT] = "{w} did not give a value back. Use return with a value in it.",
    [LOGO_E_BAD_COLOUR] = "I don't know that colour. Try RED, BLUE or GREEN, or three numbers from 0 to 255.",
};

static const char *sentence_of(const struct logo_error *e) {
    const char *said = e->kind < LOGO_ERRORS && e->style == STYLE_C ? c_like[e->kind] : NULL;
    said = said == NULL && e->kind < LOGO_ERRORS ? classic[e->kind] : said;
    return said != NULL ? said : "Something went wrong.";
}

/* A line of the style that shows the word in use, or "" when the word is none of the turtle's. */
static const char *example_of(const struct logo_error *e) {
    size_t n = strlen(e->word);
    enum logo_word word = e->style == STYLE_C ? words_find_c(e->word, n) : words_find(e->word, n);
    const struct logo_word_info *info = words_info(word);
    if (info == NULL) {
        return "";
    }
    return e->style == STYLE_C && info->c_example != NULL ? info->c_example : info->example;
}

/* `text` added to what `out` holds, as much of it as fits. */
static void append(char *out, size_t room, const char *text) {
    size_t have = strlen(out);
    if (have + 1u < room) {
        snprintf(out + have, room - have, "%s", text);
    }
}

/* The sentence added with the word put where {w} stands. */
static void append_sentence(char *out, size_t room, const char *sentence, const char *word) {
    char piece[2] = {0, 0};
    for (const char *at = sentence; *at != '\0'; at++) {
        if (strncmp(at, "{w}", 3) == 0) {
            append(out, room, word[0] != '\0' ? word : "that");
            at += 2;
        } else {
            piece[0] = *at;
            append(out, room, piece);
        }
    }
}

/* What helps after the sentence: the word that was nearly typed, a line to try, the two `;` of a for. */
static void append_help(const struct logo_error *e, char *out, size_t room) {
    const char *example = example_of(e);
    bool wants_example = e->kind == LOGO_E_MISSING_INPUT || e->kind == LOGO_E_MISSING_OPEN || e->kind == LOGO_E_WRONG_COUNT;
    if (e->hint[0] != '\0') {
        append(out, room, " Did you mean ");
        append(out, room, e->hint);
        append(out, room, "?");
    } else if (e->kind == LOGO_E_UNKNOWN_NAME) {
        append(out, room, " Make it first, like this: int ");
        append(out, room, e->word);
        append(out, room, " = 0;");
    }
    if (wants_example && example[0] != '\0') {
        append(out, room, " Try: ");
        append(out, room, example);
    }
    if (e->kind == LOGO_E_MISSING_SEMICOLON && strcmp(e->word, "for") == 0) {
        append(out, room, " A for needs two of them: for (int i = 0; i < 4; i++)");
    }
}

void message_of(const struct logo_error *e, bool with_line, char *out, size_t room) {
    if (room == 0) {
        return;
    }
    out[0] = '\0';
    if (e->kind == LOGO_FINE) {
        return;
    }
    if (e->line > 0 && (with_line || e->library)) {
        snprintf(out, room, e->library ? "In the program, line %u: " : "Line %u: ", (unsigned)e->line);
    }
    append_sentence(out, room, sentence_of(e), e->word);
    append_help(e, out, room);
}
