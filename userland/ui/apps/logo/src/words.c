#include "words.h"

#include <stdbool.h>
#include <string.h>

static const struct logo_word_info table[W_COUNT] = {
    [W_FORWARD] = {"forward", "fd", 1, WORD_COMMAND, "forward 50", "walk ahead that many steps", "move_turtle", "move_turtle(50);"},
    [W_BACK] = {"back", "bk", 1, WORD_COMMAND, "back 50", "walk backwards", "move_back", "move_back(50);"},
    [W_LEFT] = {"left", "lt", 1, WORD_COMMAND, "left 90", "turn left, in degrees", "turn_left", "turn_left(90);"},
    [W_RIGHT] = {"right", "rt", 1, WORD_COMMAND, "right 90", "turn right, in degrees", "turn_right", "turn_right(90);"},
    [W_PENUP] = {"penup", "pu", 0, WORD_COMMAND, "penup", "lift the pen: no drawing", "pen_up", "pen_up();"},
    [W_PENDOWN] = {"pendown", "pd", 0, WORD_COMMAND, "pendown", "pen down: draw again", "pen_down", "pen_down();"},
    [W_HOME] = {"home", NULL, 0, WORD_COMMAND, "home", "back to the middle, facing up", "go_home", "go_home();"},
    [W_CLEARSCREEN] = {"clearscreen", "cs", 0, WORD_COMMAND, "clearscreen", "wipe the field and go home", "clear_screen", "clear_screen();"},
    [W_CLEAN] = {"clean", NULL, 0, WORD_COMMAND, "clean", "wipe the field, stay there", "clean", "clean();"},
    [W_HIDETURTLE] = {"hideturtle", "ht", 0, WORD_COMMAND, "hideturtle", "hide the turtle", "hide_turtle", "hide_turtle();"},
    [W_SHOWTURTLE] = {"showturtle", "st", 0, WORD_COMMAND, "showturtle", "show the turtle again", "show_turtle", "show_turtle();"},
    [W_SETPENCOLOR] = {"setpencolor", "setpc", 1, WORD_COMMAND, "setpencolor \"red",
                       "pen colour: a name or 0 to 15", "set_pen_color", "set_pen_color(RED);"},
    [W_SETPENSIZE] = {"setpensize", NULL, 1, WORD_COMMAND, "setpensize 3", "pen thickness, 1 to 20", "set_pen_size", "set_pen_size(3);"},
    [W_SETXY] = {"setxy", NULL, 2, WORD_COMMAND, "setxy 100 50", "go to a place (middle: 0 0)", "set_position", "set_position(100, 50);"},
    [W_SETHEADING] = {"setheading", "seth", 1, WORD_COMMAND, "setheading 90", "face a way: 0 up, 90 right", "set_heading", "set_heading(90);"},
    [W_FILL] = {"fill", NULL, 0, WORD_COMMAND, "fill", "pour colour into a shape", "fill", "fill();"},
    [W_WAIT] = {"wait", NULL, 1, WORD_COMMAND, "wait 30", "rest: 60 is one second", "wait", "wait(30);"},
    [W_PRINT] = {"print", NULL, 1, WORD_COMMAND, "print 2 + 3", "write a value in the log", "print", "print(2 + 3);"},
    [W_REPEAT] = {"repeat", NULL, 1, WORD_FORM, "repeat 4 [fd 50 rt 90]", "do it that many times", NULL, NULL},
    [W_IF] = {"if", NULL, 1, WORD_FORM, "if :size < 5 [stop]", "only when it is true", NULL, NULL},
    [W_IFELSE] = {"ifelse", NULL, 1, WORD_FORM, "ifelse :n > 3 [rt 90] [lt 90]", "one or the other", NULL, NULL},
    [W_TO] = {"to", NULL, 0, WORD_FORM, "to square :size ... end", "teach a new word", NULL, NULL},
    [W_END] = {"end", NULL, 0, WORD_FORM, "end", "the end of a new word", NULL, NULL},
    [W_STOP] = {"stop", NULL, 0, WORD_FORM, "stop", "leave the word", NULL, NULL},
    [W_OUTPUT] = {"output", "op", 1, WORD_FORM, "output :n * 2", "leave it, giving a value", NULL, NULL},
    [W_MAKE] = {"make", NULL, 2, WORD_FORM, "make \"size 10", "keep a value under a name", NULL, NULL},
    [W_REPCOUNT] = {"repcount", NULL, 0, WORD_OPERATION, "print repcount", "the round of repeat: 1, 2, 3", "repcount", "print(repcount());"},
    [W_RANDOM] = {"random", NULL, 1, WORD_OPERATION, "fd random 100", "a surprise number below it", "random", "move_turtle(random(100));"},
    [W_SQRT] = {"sqrt", NULL, 1, WORD_OPERATION, "print sqrt 16", "the square root", "sqrt", "print(sqrt(16));"},
    [W_SIN] = {"sin", NULL, 1, WORD_OPERATION, "print sin 30", "the sine of an angle", "sin", "print(sin(30));"},
    [W_COS] = {"cos", NULL, 1, WORD_OPERATION, "print cos 60", "the cosine of an angle", "cos", "print(cos(60));"},
    [W_XCOR] = {"xcor", NULL, 0, WORD_OPERATION, "print xcor", "how far right of the middle", "x_position", "print(x_position());"},
    [W_YCOR] = {"ycor", NULL, 0, WORD_OPERATION, "print ycor", "how far above the middle", "y_position", "print(y_position());"},
    [W_HEADING] = {"heading", NULL, 0, WORD_OPERATION, "print heading", "the way the turtle faces", "heading", "print(heading());"},
    [W_SETPENRGB] = {NULL, NULL, 3, WORD_COMMAND, "", "mix red, green, blue: 0 to 255",
                     "set_pen_color", "set_pen_color(255, 128, 0);"},
};

static const char *const colour_names[WORDS_COLOURS] = {
    "black", "blue", "green", "cyan", "red", "magenta", "yellow", "white",
    "brown", "tan", "forest", "aqua", "pink", "purple", "orange", "grey",
};

static const uint32_t palette[WORDS_COLOURS] = {
    0x1c1c1cu, 0x1f5fd0u, 0x2fa84fu, 0x1fb5c9u, 0xd93a2bu, 0xc43fb5u, 0xf2c417u, 0xffffffu,
    0x8a5a2bu, 0xc9a66bu, 0x1f6b3au, 0x55c7b0u, 0xf08a9bu, 0x7a3fc4u, 0xf28a17u, 0x8a8f98u,
};

static char lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c + ('a' - 'A')) : c;
}

int words_same(const char *a, size_t n, const char *b) {
    if (b == NULL || strlen(b) != n) {
        return 0;
    }
    for (size_t i = 0; i < n; i++) {
        if (lower(a[i]) != b[i]) {
            return 0;
        }
    }
    return 1;
}

enum logo_word words_find(const char *name, size_t n) {
    for (uint32_t w = W_NONE + 1u; w < W_COUNT; w++) {
        if (words_same(name, n, table[w].name) || words_same(name, n, table[w].alias)) {
            return (enum logo_word)w;
        }
    }
    return W_NONE;
}

enum logo_word words_find_c(const char *name, size_t n) {
    for (uint32_t w = W_NONE + 1u; w < W_COUNT; w++) {
        bool named = words_same(name, n, table[w].c_name) || words_same(name, n, table[w].name) || words_same(name, n, table[w].alias);
        if (named && table[w].kind != WORD_FORM && w != W_SETPENRGB) {
            return (enum logo_word)w;
        }
    }
    return W_NONE;
}

const struct logo_word_info *words_info(enum logo_word word) {
    return word > W_NONE && word < W_COUNT ? &table[word] : NULL;
}

int words_colour(const char *name, size_t n) {
    for (int i = 0; i < WORDS_COLOURS; i++) {
        if (words_same(name, n, colour_names[i])) {
            return i;
        }
    }
    return words_same(name, n, "gray") ? 15 : -1;
}

const char *words_colour_name(uint32_t index) {
    return index < WORDS_COLOURS ? colour_names[index] : NULL;
}

uint32_t words_palette(uint32_t index) {
    return index < WORDS_COLOURS ? palette[index] : 0u;
}
