/* words: the words Logo knows before a child teaches it any: the turtle's
 * commands, the forms that shape a program (repeat, if, to), the
 * operations that give a value back, and the sixteen pen colours. Every
 * name and short form is in the one table here, so that the compiler, the
 * help page and the "did you mean" hint all read the same list. Names are
 * matched without regard to case. Pure. */
#ifndef RIO_LOGO_WORDS_H
#define RIO_LOGO_WORDS_H

#include <stddef.h>
#include <stdint.h>

enum logo_word {
    W_NONE = 0,
    W_FORWARD, W_BACK, W_LEFT, W_RIGHT, W_PENUP, W_PENDOWN, W_HOME, W_CLEARSCREEN, W_CLEAN, W_HIDETURTLE,
    W_SHOWTURTLE, W_SETPENCOLOR, W_SETPENSIZE, W_SETXY, W_SETHEADING, W_FILL, W_WAIT, W_PRINT,
    W_REPEAT, W_IF, W_IFELSE, W_TO, W_END, W_STOP, W_OUTPUT, W_MAKE,
    W_REPCOUNT, W_RANDOM, W_SQRT, W_SIN, W_COS, W_XCOR, W_YCOR, W_HEADING,
    W_SETPENRGB, /* the C-like set_pen_color(red, green, blue): no classic name */
    W_COUNT
};

enum logo_word_kind {
    WORD_COMMAND,   /* does something: forward 50 */
    WORD_FORM,      /* shapes the program: repeat, if, to */
    WORD_OPERATION, /* gives a value: random 10 */
};

struct logo_word_info {
    const char *name;    /* the long name */
    const char *alias;   /* the short form, or NULL */
    uint8_t inputs;      /* how many values follow it */
    uint8_t kind;        /* an enum logo_word_kind */
    const char *example; /* a line a child can type */
    const char *help;    /* what it does, for the help page */
    const char *c_name;    /* its function in the C-like style, or NULL when that style has its own way */
    const char *c_example; /* a line of that style */
};

#define WORDS_COLOURS 16

/* The word a name or short form means, or W_NONE. `n` bytes, any case. */
enum logo_word words_find(const char *name, size_t n);

/* The command or operation a C-like function name means: its descriptive
 * name (move_turtle) or its classic name or short form (forward, fd).
 * W_NONE for anything else, the classic forms (repeat, to, make) included. */
enum logo_word words_find_c(const char *name, size_t n);

/* What is known of a word; NULL for W_NONE and anything past the table. */
const struct logo_word_info *words_info(enum logo_word word);

/* The pen colour a colour word names (0 to 15), or -1 for any other word. */
int words_colour(const char *name, size_t n);

/* A pen colour's name; NULL past the sixteen. */
const char *words_colour_name(uint32_t index);

/* A pen colour as 0xRRGGBB; black past the sixteen. */
uint32_t words_palette(uint32_t index);

/* Whether two names are the same without regard to case, `n` bytes of `a` against the whole of `b`. */
int words_same(const char *a, size_t n, const char *b);

#endif
