/* program: a text compiled into a short list of steps for the machine
 * (machine.h) to carry out. Two front ends write the same steps: classic
 * Logo (compile.c) and the C-like style (cfront.c), so the turtle, the
 * bounds, the Stop button and the drawing check are one and the same for
 * both. Compiling finds every mistake of form before the turtle moves: a
 * word nobody taught, a bracket left open, a command with nothing after it.
 * Each mistake is a `struct logo_error` that says what, on which line and,
 * for a word that is nearly a known one, which.
 *
 * Two texts are compiled together: the `library` (the program in the
 * editor, of which only what it teaches is taken: `to ... end` words, or
 * C-like functions and the values declared outside them) and the `text` to
 * run (the editor's program itself, or one line typed under the field).
 *
 * **Everything is bounded**, because the text is a child's: its length, a
 * word's length, how deep brackets nest, how many words are taught, how
 * many names are kept, how many steps come out. Past a bound the text is
 * refused with a reason and nothing was run. No memory is asked for. Pure. */
#ifndef RIO_LOGO_PROGRAM_H
#define RIO_LOGO_PROGRAM_H

#include <stdbool.h>
#include <stdint.h>

#include "lex.h"
#include "words.h"

#define LOGO_TEXT_MAX 16384u  /* bytes of one text */
#define LOGO_TOKENS_MAX 8192u /* tokens of both texts together */
#define LOGO_CODE_MAX 12288u  /* steps */
#define LOGO_NUMBERS_MAX 1024u
#define LOGO_POOL_MAX 8192u   /* bytes of quoted words, lists and strings */
#define LOGO_PROCS_MAX 64u    /* words taught with `to`, or functions */
#define LOGO_PARAMS_MAX 8u
#define LOGO_LOCALS_MAX 32u   /* a function's inputs and its own values together */
#define LOGO_NAMES_MAX 128u   /* names of values kept outside any function */
#define LOGO_NEST_MAX 24      /* brackets inside brackets */

enum logo_style { STYLE_CLASSIC = 0, STYLE_C = 1, STYLES };

enum logo_error_kind {
    LOGO_FINE = 0,
    /* found while compiling, either style */
    LOGO_E_TEXT_TOO_LONG, LOGO_E_WORD_TOO_LONG, LOGO_E_STRAY_BYTE, LOGO_E_NUMBER_WITH_LETTERS, LOGO_E_UNKNOWN_WORD,
    LOGO_E_MISSING_INPUT, LOGO_E_UNUSED_VALUE, LOGO_E_NO_VALUE_FROM, LOGO_E_MISSING_OPEN, LOGO_E_MISSING_CLOSE,
    LOGO_E_STRAY_CLOSE, LOGO_E_MISSING_PAREN, LOGO_E_TOO_NESTED, LOGO_E_TO_INSIDE, LOGO_E_TO_NO_NAME, LOGO_E_TO_TAKEN,
    LOGO_E_TO_TWICE, LOGO_E_MISSING_END, LOGO_E_STRAY_END, LOGO_E_TOO_MANY_PROCS, LOGO_E_TOO_MANY_PARAMS,
    LOGO_E_TOO_MANY_NAMES, LOGO_E_TOO_BIG, LOGO_E_STOP_OUTSIDE, LOGO_E_MAKE_NAME,
    /* the C-like style's own */
    LOGO_E_MISSING_SEMICOLON, LOGO_E_UNKNOWN_NAME, LOGO_E_NAME_TWICE, LOGO_E_BREAK_OUTSIDE, LOGO_E_WRONG_COUNT,
    LOGO_E_NOT_IN_THIS_C, LOGO_E_OPEN_STRING, LOGO_E_OPEN_COMMENT, LOGO_E_UNEXPECTED,
    /* found while running */
    LOGO_E_NO_VALUE, LOGO_E_NOT_A_NUMBER, LOGO_E_DIVIDE_BY_ZERO, LOGO_E_BAD_NUMBER, LOGO_E_TOO_DEEP,
    LOGO_E_TOO_MANY_STEPS, LOGO_E_TOO_MANY_LINES, LOGO_E_NO_OUTPUT, LOGO_E_BAD_COLOUR, LOGO_E_TOO_MUCH_KEPT,
    /* compiled all the same, and said as a hint */
    LOGO_W_ASSIGN_IN_CONDITION,
    LOGO_ERRORS
};

struct logo_error {
    enum logo_error_kind kind;
    enum logo_style style;        /* which style's words the message uses */
    uint16_t line;                /* 0: not known */
    bool library;                 /* the line is the editor's program, not the line typed */
    char word[LEX_WORD_MAX + 1u]; /* the word it is about, or "" */
    char hint[LEX_WORD_MAX + 1u]; /* a known word that is near it, or "" */
};

enum logo_op {
    OP_HALT, OP_NUMBER, OP_WORD, OP_LIST, OP_GLOBAL, OP_LOCAL, OP_SET_GLOBAL, OP_SET_LOCAL, OP_ADD, OP_SUB, OP_MUL,
    OP_DIV, OP_NEG, OP_LESS, OP_GREATER, OP_EQUAL, OP_PRIM, OP_CALL, OP_CALL_VALUE, OP_JUMP, OP_JUMP_FALSE,
    OP_REPEAT, OP_NEXT, OP_RETURN, OP_OUTPUT,
    OP_MOD, OP_LESS_EQUAL, OP_GREATER_EQUAL, OP_NOT_EQUAL, OP_NOT, OP_TRUTH, OP_TRUNCATE, OP_RESERVE, OP_UNLOOP,
    OP_COUNT
};

struct logo_step {
    uint8_t op;    /* an enum logo_op */
    uint16_t line; /* the line of the text it came from */
    int32_t arg;
};

struct logo_proc {
    char name[LEX_WORD_MAX + 1u]; /* in small letters */
    uint8_t params;
    uint8_t gives;                   /* C-like: 0 nothing (void), 1 a whole number, 2 any number */
    uint16_t param[LOGO_PARAMS_MAX]; /* classic: each input's name, as a number of `name` */
    int32_t entry;                   /* its first step; -1 until its body was compiled */
    uint16_t line;
    bool library;
    bool called;       /* some step calls it */
    bool calls_itself; /* its own body does */
};

/* What a program is made with, whichever style wrote it: what a task may ask for. */
enum logo_fact {
    FACT_LOOP = 1u << 0,      /* repeat, for, while */
    FACT_VALUE = 1u << 1,     /* a value kept under a name: make, int, float */
    FACT_CHOICE = 1u << 2,    /* if, ifelse */
    FACT_WHILE = 1u << 3,     /* a loop that runs while something is true */
};

struct logo_program {
    struct logo_step code[LOGO_CODE_MAX];
    uint32_t steps;
    double number[LOGO_NUMBERS_MAX];
    uint32_t numbers;
    struct logo_proc proc[LOGO_PROCS_MAX];
    uint32_t procs;
    uint32_t facts; /* enum logo_fact bits */
    /* What outlives one compile, so that a value made by one line is there for the next: */
    char name[LOGO_NAMES_MAX][LEX_WORD_MAX + 1u];
    uint8_t name_type[LOGO_NAMES_MAX]; /* C-like: 0 not declared, 1 a whole number, 2 any number */
    uint32_t names;
    char pool[LOGO_POOL_MAX]; /* quoted words, lists and strings, each with its end */
    uint32_t pooled;
};

/* Everything forgotten, the names and the kept words too: a new program. */
void logo_program_reset(struct logo_program *p);

/* `text` compiled as classic Logo, with the words taught in `library`
 * (NULL: none) known to it. False with `*e` filled in; the program then has
 * no steps to run. */
bool logo_compile(struct logo_program *p, const char *library, const char *text, struct logo_error *e);

/* The same for the C-like style (cfront.c). True with `e->kind` a
 * LOGO_W_ hint when it compiled but something in it looks like a slip. */
bool logo_compile_c(struct logo_program *p, const char *library, const char *text, struct logo_error *e);

/* Either, by style. */
bool logo_compile_as(enum logo_style style, struct logo_program *p, const char *library, const char *text,
                     struct logo_error *e);

/* The taught word or function of that name (`n` bytes, any case): its number, or -1. */
int logo_proc_find(const struct logo_program *p, const char *name, uint32_t n);

/* ── what both front ends build a program with (build.c) ─────────────── */

/* The program made empty for a new compile; its names and kept words stay. */
void build_begin(struct logo_program *p);

/* One more step. False when there is no room. */
bool build_step(struct logo_program *p, enum logo_op op, int32_t arg, uint16_t line);

/* The number of the name (`n` bytes, kept in small letters), added when new. -1 when the table is full. */
int build_name(struct logo_program *p, const char *name, uint32_t n);

/* Where `n` bytes of text lie in the pool, added when new. -1 when it is full. */
int build_text(struct logo_program *p, const char *text, uint32_t n);

/* Where a number lies in the number table, added when new. -1 when it is full. */
int build_number(struct logo_program *p, double value);

/* A new taught word of that name with no body yet: its number, or -1 when the table is full. */
int build_proc(struct logo_program *p, const char *name, uint32_t n);

/* `n` bytes copied in small letters with an end, cut to a word's length. */
void build_lower(char *out, const char *from, uint32_t n);

#endif
