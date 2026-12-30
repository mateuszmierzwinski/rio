/* cfront: the C-like style compiled into the same steps as classic Logo
 * (program.h says what both write). A child-sized part of C:
 *
 *   program    := { function | statement }
 *   function   := type NAME "(" [ "void" | type NAME { "," type NAME } ] ")" block
 *   type       := "void" | "int" | "float" | "double"
 *   block      := "{" { statement } "}"
 *   statement  := block | ";" | declaration ";" | simple ";"
 *               | "if" "(" value ")" statement [ "else" statement ]
 *               | "for" "(" [ declaration | simple ] ";" [ value ] ";" [ simple ] ")" statement
 *               | "while" "(" value ")" statement
 *               | "repeat" "(" value ")" statement
 *               | "break" ";" | "continue" ";" | "return" [ value ] ";"
 *   declaration:= ("int" | "float" | "double") NAME [ "=" value ] { "," NAME [ "=" value ] }
 *   simple     := NAME ( "=" | "+=" | "-=" | "*=" | "/=" ) value | NAME "++" | NAME "--"
 *               | "++" NAME | "--" NAME | NAME "(" [ value { "," value } ] ")"
 *   value      := the signs  ||  &&  == !=  < <= > >=  + -  * / %  in C's order, then
 *                 "!" value | "-" value | NUMBER | STRING | NAME | NAME "(" ... ")" | "(" value ")"
 *
 * Every value is a number. A value of type `int` is a whole number: what is
 * put into it loses its fraction, and `/` between two whole numbers gives a
 * whole number, as in C. `float` and `double` are the same thing. Names are
 * matched without regard to case, as in classic Logo. If a function `main`
 * with no inputs exists and nothing called it, it runs after the statements
 * that stand outside any function. */
#include <string.h>

#include "clex.h"
#include "program.h"
#include "suggest.h"

enum { FROM_TEXT = 0, FROM_LIBRARY = 1 };
enum { TYPE_NONE = -1, TYPE_VOID = 0, TYPE_INT = 1, TYPE_FLOAT = 2, TYPE_TEXT = 3 };

#define LOOP_JUMPS 16u

struct variable {
    char name[LEX_WORD_MAX + 1u];
    uint8_t type;
};

/* A name found: a function's own value by its slot, or one kept outside by its name's number. */
struct found {
    bool local;
    int32_t at;
    int type;
};

struct loop {
    bool counted;             /* a `repeat`: the machine counts it, and leaving it early must say so */
    int32_t again;            /* the step `continue` goes to; -1: not written yet, `on` is patched */
    uint32_t out[LOOP_JUMPS]; /* the jumps of `break`, patched to the loop's end */
    uint32_t outs;
    uint32_t on[LOOP_JUMPS];
    uint32_t ons;
};

struct cc {
    struct logo_program *p;
    struct logo_error *e;
    const char *source[2];
    uint32_t at, count;
    bool main_called; /* the program calls its `main` itself, from outside it */
    int32_t fn;    /* the function whose body is being compiled, or -1 */
    int32_t depth; /* blocks and values inside one another */
    struct variable var[LOGO_LOCALS_MAX]; /* the function's values that can be seen here; its slots are their places */
    uint32_t vars, slots;                 /* seen now; the most the function ever held */
    struct loop loop[LOGO_NEST_MAX + 1];
    uint32_t loops;
    int type; /* of the value just compiled */
};

static struct clex_token tokens[LOGO_TOKENS_MAX + 1u];
static uint8_t token_from[LOGO_TOKENS_MAX + 1u];

static bool statement(struct cc *c);
static bool value(struct cc *c, int level);

/* ── tokens and faults ───────────────────────────────────────────────── */

static uint8_t kind(const struct cc *c) {
    return tokens[c->at].kind;
}

static const char *letters(const struct cc *c, uint32_t token) {
    return c->source[token_from[token]] + tokens[token].at;
}

static bool is_name(const struct cc *c, uint32_t token, const char *word) {
    return tokens[token].kind == C_NAME && words_same(letters(c, token), tokens[token].n, word) != 0;
}

/* The first mistake is kept with the token it is about. Always false. */
static bool fail(struct cc *c, enum logo_error_kind what, uint32_t token) {
    if (c->e->kind == LOGO_FINE || c->e->kind == LOGO_W_ASSIGN_IN_CONDITION) {
        *c->e = (struct logo_error){.kind = what, .style = STYLE_C, .line = tokens[token].line,
                                    .library = token_from[token] == FROM_LIBRARY};
        build_lower(c->e->word, letters(c, token), tokens[token].kind == C_END ? 0 : tokens[token].n);
    }
    return false;
}

static bool fail_here(struct cc *c, enum logo_error_kind what) {
    return fail(c, what, c->at);
}

static bool emit(struct cc *c, enum logo_op op, int32_t arg) {
    uint16_t line = tokens[c->at > 0 ? c->at - 1u : 0].line;
    return build_step(c->p, op, arg, line) || fail_here(c, LOGO_E_TOO_BIG);
}

static bool emit_number(struct cc *c, double number) {
    int at = build_number(c->p, number);
    return at >= 0 ? emit(c, OP_NUMBER, at) : fail_here(c, LOGO_E_TOO_BIG);
}

/* The token must be of this kind and is passed; else the mistake `what`, about token `blame` (a sign of real C that this style lacks says so itself). */
static bool expect(struct cc *c, enum clex_kind wanted, enum logo_error_kind what, uint32_t blame) {
    if (kind(c) != wanted) {
        return kind(c) == C_OTHER ? fail_here(c, LOGO_E_NOT_IN_THIS_C) : fail(c, what, blame);
    }
    c->at++;
    return true;
}

/* The `;` that ends a statement. Missing, it is said of the line it should stand at the end of. */
static bool semicolon(struct cc *c) {
    return expect(c, C_SEMICOLON, LOGO_E_MISSING_SEMICOLON, c->at > 0 ? c->at - 1u : 0);
}

static bool enter(struct cc *c) {
    return ++c->depth <= LOGO_NEST_MAX || fail_here(c, LOGO_E_TOO_NESTED);
}

/* The type a token names, or TYPE_NONE. */
static int type_at(const struct cc *c, uint32_t token) {
    static const char *const names[] = {"void", "int", "float", "double"};
    static const int8_t types[] = {TYPE_VOID, TYPE_INT, TYPE_FLOAT, TYPE_FLOAT};
    for (uint32_t i = 0; i < 4u; i++) {
        if (is_name(c, token, names[i])) {
            return types[i];
        }
    }
    return TYPE_NONE;
}

/* ── the texts cut into tokens ───────────────────────────────────────── */

/* What decides which of the library's tokens are kept: only what begins with a type, outside any block. */
struct sieve {
    int32_t blocks, rounds;
    bool begins, keeping;
};

/* Whether a library token is kept, and the sieve moved past it. */
static bool sieve_keeps(struct cc *c, struct sieve *s, uint32_t token) {
    uint8_t k = tokens[token].kind;
    bool kept;
    if (s->begins && s->blocks == 0) {
        s->keeping = type_at(c, token) != TYPE_NONE;
        s->begins = false;
    }
    kept = s->keeping;
    s->blocks += k == C_OPEN_BLOCK ? 1 : k == C_CLOSE_BLOCK && s->blocks > 0 ? -1 : 0;
    s->rounds += k == C_OPEN ? 1 : k == C_CLOSE && s->rounds > 0 ? -1 : 0;
    s->begins = s->blocks == 0 && (k == C_CLOSE_BLOCK || (k == C_SEMICOLON && s->rounds == 0));
    return kept;
}

static bool fail_lex(struct cc *c, int from, const struct clex *l, const struct clex_token *t) {
    static const enum logo_error_kind kinds[] = {
        [CLEX_WORD_TOO_LONG] = LOGO_E_WORD_TOO_LONG, [CLEX_STRAY_BYTE] = LOGO_E_STRAY_BYTE,
        [CLEX_NUMBER_WITH_LETTERS] = LOGO_E_NUMBER_WITH_LETTERS, [CLEX_OPEN_STRING] = LOGO_E_OPEN_STRING,
        [CLEX_OPEN_COMMENT] = LOGO_E_OPEN_COMMENT};
    tokens[c->count] = *t, token_from[c->count] = (uint8_t)from;
    tokens[c->count].kind = C_NAME;
    return fail(c, kinds[l->fault], c->count);
}

/* All of one text's tokens after those already there. */
static bool gather(struct cc *c, int from, const char *text) {
    size_t n = text != NULL ? strnlen(text, LOGO_TEXT_MAX + 1u) : 0;
    struct sieve sieve = {.begins = true};
    struct clex l;
    c->source[from] = text != NULL ? text : "";
    clex_begin(&l, c->source[from], n <= LOGO_TEXT_MAX ? n : 0);
    for (;;) {
        struct clex_token *t = &tokens[c->count];
        token_from[c->count] = (uint8_t)from;
        if (!clex_next(&l, t)) {
            return fail_lex(c, from, &l, t);
        }
        if (n > LOGO_TEXT_MAX || (t->kind != C_END && c->count >= LOGO_TOKENS_MAX)) {
            return fail(c, LOGO_E_TEXT_TOO_LONG, c->count);
        }
        if (t->kind == C_END) {
            return true;
        }
        c->count += from == FROM_TEXT || sieve_keeps(c, &sieve, c->count) ? 1u : 0u;
    }
}

/* ── the functions, found before anything is compiled ────────────────── */

/* Whether a function begins at this token: a type, a name and a round bracket. */
static bool begins_function(const struct cc *c, uint32_t at) {
    return type_at(c, at) != TYPE_NONE && tokens[at + 1u].kind == C_NAME && at + 2u <= c->count &&
           tokens[at + 2u].kind == C_OPEN;
}

/* The inputs between a function's round brackets, counted and their types kept. */
static bool declare_params(struct cc *c, struct logo_proc *proc, uint32_t at) {
    if (is_name(c, at, "void") && tokens[at + 1u].kind == C_CLOSE) {
        return true;
    }
    while (tokens[at].kind != C_CLOSE) {
        int type = type_at(c, at);
        if (type != TYPE_INT && type != TYPE_FLOAT) {
            return fail(c, tokens[at].kind == C_END ? LOGO_E_MISSING_PAREN : LOGO_E_UNEXPECTED, at);
        }
        if (tokens[at + 1u].kind != C_NAME || proc->params >= LOGO_PARAMS_MAX) {
            return fail(c, tokens[at + 1u].kind != C_NAME ? LOGO_E_UNEXPECTED : LOGO_E_TOO_MANY_PARAMS, at + 1u);
        }
        proc->param[proc->params++] = (uint16_t)type;
        at += tokens[at + 2u].kind == C_COMMA ? 3u : 2u;
    }
    return true;
}

static bool declare(struct cc *c, uint32_t at) {
    const char *name = letters(c, at + 1u);
    uint32_t n = tokens[at + 1u].n;
    int made;
    if (words_find_c(name, n) != W_NONE || words_colour(name, n) >= 0) {
        return fail(c, LOGO_E_TO_TAKEN, at + 1u);
    }
    if (logo_proc_find(c->p, name, n) >= 0) {
        return fail(c, LOGO_E_TO_TWICE, at + 1u);
    }
    made = build_proc(c->p, name, n);
    if (made < 0) {
        return fail(c, LOGO_E_TOO_MANY_PROCS, at + 1u);
    }
    c->p->proc[made].gives = (uint8_t)type_at(c, at);
    c->p->proc[made].line = tokens[at].line;
    c->p->proc[made].library = token_from[at] == FROM_LIBRARY;
    return declare_params(c, &c->p->proc[made], at + 3u);
}

static bool declare_all(struct cc *c) {
    int32_t blocks = 0;
    for (uint32_t at = 0; at < c->count; at++) {
        if (blocks == 0 && begins_function(c, at) && !declare(c, at)) {
            return false;
        }
        blocks += tokens[at].kind == C_OPEN_BLOCK ? 1 : tokens[at].kind == C_CLOSE_BLOCK && blocks > 0 ? -1 : 0;
    }
    return true;
}

/* ── names ───────────────────────────────────────────────────────────── */

/* The value a name stands for here: the function's own first, then one declared outside. False for neither. */
static bool find(const struct cc *c, uint32_t token, struct found *f) {
    const char *name = letters(c, token);
    for (uint32_t i = c->vars; i-- > 0;) {
        if (words_same(name, tokens[token].n, c->var[i].name)) {
            *f = (struct found){.local = true, .at = (int32_t)i, .type = c->var[i].type};
            return true;
        }
    }
    for (uint32_t i = 0; i < c->p->names; i++) {
        if (c->p->name_type[i] != 0 && words_same(name, tokens[token].n, c->p->name[i])) {
            *f = (struct found){.local = false, .at = (int32_t)i, .type = c->p->name_type[i]};
            return true;
        }
    }
    return false;
}

/* A name nobody declared: said with the nearest name that is known here. */
static bool fail_unknown_name(struct cc *c, uint32_t token) {
    struct suggest_best best = {NULL, 0};
    for (uint32_t i = 0; i < c->vars; i++) {
        suggest_weigh(&best, letters(c, token), tokens[token].n, c->var[i].name);
    }
    for (uint32_t i = 0; i < c->p->names; i++) {
        suggest_weigh(&best, letters(c, token), tokens[token].n, c->p->name_type[i] != 0 ? c->p->name[i] : NULL);
    }
    (void)fail(c, LOGO_E_UNKNOWN_NAME, token);
    if (best.word != NULL && c->e->hint[0] == '\0') {
        build_lower(c->e->hint, best.word, (uint32_t)strlen(best.word));
    }
    return false;
}

static bool fail_unknown_function(struct cc *c, uint32_t token) {
    struct suggest_best best = {NULL, 0};
    for (uint32_t w = W_NONE + 1u; w < W_COUNT; w++) {
        const struct logo_word_info *info = words_info((enum logo_word)w);
        suggest_weigh(&best, letters(c, token), tokens[token].n, info->c_name);
        suggest_weigh(&best, letters(c, token), tokens[token].n, info->kind != WORD_FORM ? info->name : NULL);
    }
    for (uint32_t i = 0; i < c->p->procs; i++) {
        suggest_weigh(&best, letters(c, token), tokens[token].n, c->p->proc[i].name);
    }
    (void)fail(c, LOGO_E_UNKNOWN_WORD, token);
    if (best.word != NULL && c->e->hint[0] == '\0') {
        build_lower(c->e->hint, best.word, (uint32_t)strlen(best.word));
    }
    return false;
}

/* A new value of this name and type declared here. False, the mistake kept, when it cannot be. */
static bool declare_value(struct cc *c, uint32_t token, int type, struct found *f) {
    int name;
    if (c->fn < 0) {
        name = build_name(c->p, letters(c, token), tokens[token].n);
        if (name < 0) {
            return fail(c, LOGO_E_TOO_MANY_NAMES, token);
        }
        c->p->name_type[name] = (uint8_t)type;
        *f = (struct found){.local = false, .at = name, .type = type};
        return true;
    }
    if (c->vars >= LOGO_LOCALS_MAX) {
        return fail(c, LOGO_E_TOO_MANY_NAMES, token);
    }
    build_lower(c->var[c->vars].name, letters(c, token), tokens[token].n);
    c->var[c->vars].type = (uint8_t)type;
    *f = (struct found){.local = true, .at = (int32_t)c->vars++, .type = type};
    c->slots = c->vars > c->slots ? c->vars : c->slots;
    return true;
}

static bool load(struct cc *c, const struct found *f) {
    c->type = f->type;
    return emit(c, f->local ? OP_LOCAL : OP_GLOBAL, f->at);
}

/* The value just compiled put under the name; a whole-number name drops its fraction. */
static bool store(struct cc *c, const struct found *f) {
    if (f->type == TYPE_INT && c->type != TYPE_INT && !emit(c, OP_TRUNCATE, 0)) {
        return false;
    }
    return emit(c, f->local ? OP_SET_LOCAL : OP_SET_GLOBAL, f->at);
}

/* ── calls ───────────────────────────────────────────────────────────── */

/* The values between a call's round brackets, compiled; how many into `*count`. `types`: each one's wanted type, or NULL. */
static bool arguments(struct cc *c, uint32_t name, uint32_t *count, const uint16_t *types) {
    *count = 0;
    c->at += 2;
    while (kind(c) != C_CLOSE) {
        if (*count > 0 && !expect(c, C_COMMA, LOGO_E_MISSING_PAREN, name)) {
            return false;
        }
        if (!value(c, 0)) {
            return false;
        }
        if (types != NULL && *count < LOGO_PARAMS_MAX && types[*count] == TYPE_INT && c->type != TYPE_INT &&
            !emit(c, OP_TRUNCATE, 0)) {
            return false;
        }
        if (++*count > LOGO_PARAMS_MAX) {
            return fail(c, LOGO_E_WRONG_COUNT, name);
        }
    }
    c->at++;
    return true;
}

/* A call of one of the turtle's own functions. `wanted`: its value is used. */
static bool call_known(struct cc *c, enum logo_word word, bool wanted) {
    const struct logo_word_info *info = words_info(word);
    uint32_t name = c->at, count;
    if ((info->kind == WORD_OPERATION) != wanted) {
        return fail(c, wanted ? LOGO_E_NO_VALUE_FROM : LOGO_E_UNUSED_VALUE, name);
    }
    if (!arguments(c, name, &count, NULL)) {
        return false;
    }
    if (word == W_SETPENCOLOR && count == 3u) {
        word = W_SETPENRGB;
    } else if (count != info->inputs) {
        return fail(c, LOGO_E_WRONG_COUNT, name);
    }
    c->type = word == W_RANDOM || word == W_REPCOUNT ? TYPE_INT : TYPE_FLOAT;
    return emit(c, OP_PRIM, (int32_t)word);
}

/* A call of a function the program wrote. */
static bool call_own(struct cc *c, int proc, bool wanted) {
    struct logo_proc *p = &c->p->proc[proc];
    uint32_t name = c->at, count;
    if (wanted && p->gives == TYPE_VOID) {
        return fail(c, LOGO_E_NO_VALUE_FROM, name);
    }
    if (!arguments(c, name, &count, p->param)) {
        return false;
    }
    if (count != p->params) {
        return fail(c, LOGO_E_WRONG_COUNT, name);
    }
    p->called = true;
    p->calls_itself = p->calls_itself || proc == c->fn;
    c->main_called = c->main_called || (proc != c->fn && strcmp(p->name, "main") == 0);
    c->type = p->gives == TYPE_INT ? TYPE_INT : TYPE_FLOAT;
    return emit(c, wanted ? OP_CALL_VALUE : OP_CALL, proc);
}

/* NAME "(" ... ")" where the token stands. */
static bool call(struct cc *c, bool wanted) {
    enum logo_word word = words_find_c(letters(c, c->at), tokens[c->at].n);
    int proc = logo_proc_find(c->p, letters(c, c->at), tokens[c->at].n);
    if (proc >= 0) {
        return call_own(c, proc, wanted);
    }
    return word != W_NONE ? call_known(c, word, wanted) : fail_unknown_function(c, c->at);
}

/* ── values ──────────────────────────────────────────────────────────── */

/* A name where a value is wanted: a call, a declared value, a colour or true and false. */
static bool name_value(struct cc *c) {
    struct found f;
    int colour = words_colour(letters(c, c->at), tokens[c->at].n);
    if (tokens[c->at + 1u].kind == C_OPEN) {
        return call(c, true);
    }
    if (find(c, c->at, &f)) {
        c->at++;
        return load(c, &f);
    }
    if (colour < 0 && !is_name(c, c->at, "true") && !is_name(c, c->at, "false")) {
        return type_at(c, c->at) != TYPE_NONE ? fail_here(c, LOGO_E_UNEXPECTED) : fail_unknown_name(c, c->at);
    }
    c->type = TYPE_INT;
    c->at++;
    return emit_number(c, colour >= 0 ? colour : is_name(c, c->at - 1u, "true") ? 1.0 : 0.0);
}

static bool string_value(struct cc *c) {
    int at = build_text(c->p, letters(c, c->at), tokens[c->at].n);
    c->at++;
    c->type = TYPE_TEXT;
    return at >= 0 ? emit(c, OP_LIST, at) : fail_here(c, LOGO_E_TOO_BIG);
}

static bool bracketed_value(struct cc *c) {
    uint32_t open = c->at++;
    return value(c, 0) && expect(c, C_CLOSE, LOGO_E_MISSING_PAREN, open);
}

static bool primary(struct cc *c) {
    switch (kind(c)) {
    case C_NUMBER:
        c->type = tokens[c->at].whole ? TYPE_INT : TYPE_FLOAT;
        return emit_number(c, tokens[c->at++].number);
    case C_STRING:
        return string_value(c);
    case C_NAME:
        return name_value(c);
    case C_OPEN:
        return bracketed_value(c);
    case C_OTHER:
        return fail_here(c, LOGO_E_NOT_IN_THIS_C);
    default:
        return fail(c, LOGO_E_MISSING_INPUT, c->at > 0 ? c->at - 1u : 0);
    }
}

static bool unary(struct cc *c) {
    uint8_t sign = kind(c);
    bool fine;
    if (!enter(c)) {
        return false;
    }
    if (sign == C_NOT || sign == C_MINUS || sign == C_PLUS) {
        c->at++;
        fine = unary(c) && (sign == C_PLUS || emit(c, sign == C_NOT ? OP_NOT : OP_NEG, 0));
        c->type = sign == C_NOT ? TYPE_INT : c->type;
    } else {
        fine = primary(c);
    }
    c->depth--;
    return fine;
}

/* How tightly a sign binds, 0 the loosest; -1 for what joins no two values. */
static int level_of(uint8_t k) {
    static const int8_t levels[] = {[C_OR] = 0, [C_AND] = 1, [C_EQUAL] = 2, [C_NOT_EQUAL] = 2, [C_LESS] = 3,
                                    [C_LESS_EQUAL] = 3, [C_GREATER] = 3, [C_GREATER_EQUAL] = 3, [C_PLUS] = 4,
                                    [C_MINUS] = 4, [C_STAR] = 5, [C_SLASH] = 5, [C_PERCENT] = 5};
    return k >= C_OR && k <= C_PERCENT ? levels[k] : -1;
}

static enum logo_op op_of(uint8_t k) {
    static const uint8_t ops[] = {[C_EQUAL] = OP_EQUAL, [C_NOT_EQUAL] = OP_NOT_EQUAL, [C_LESS] = OP_LESS,
                                  [C_LESS_EQUAL] = OP_LESS_EQUAL, [C_GREATER] = OP_GREATER,
                                  [C_GREATER_EQUAL] = OP_GREATER_EQUAL, [C_PLUS] = OP_ADD, [C_MINUS] = OP_SUB,
                                  [C_STAR] = OP_MUL, [C_SLASH] = OP_DIV, [C_PERCENT] = OP_MOD,
                                  [C_ADD_ASSIGN] = OP_ADD, [C_SUB_ASSIGN] = OP_SUB, [C_MUL_ASSIGN] = OP_MUL,
                                  [C_DIV_ASSIGN] = OP_DIV};
    return (enum logo_op)ops[k];
}

/* Two values already compiled joined by a sign of arithmetic or comparison. Two whole numbers divide to a whole number. */
static bool join(struct cc *c, enum logo_op op, int left) {
    bool whole = left == TYPE_INT && c->type == TYPE_INT;
    if (!emit(c, op, 0) || (op == OP_DIV && whole && !emit(c, OP_TRUNCATE, 0))) {
        return false;
    }
    c->type = whole || (op != OP_ADD && op != OP_SUB && op != OP_MUL && op != OP_DIV && op != OP_MOD) ? TYPE_INT : TYPE_FLOAT;
    return true;
}

/* `&&` and `||`: the right side is only worked out when the left has not settled it. The result is 1 or 0. */
static bool logic(struct cc *c, bool is_or) {
    uint32_t skip, over;
    if ((is_or && !emit(c, OP_NOT, 0)) || !emit(c, OP_JUMP_FALSE, 0)) {
        return false;
    }
    skip = c->p->steps - 1u;
    if (!value(c, is_or ? 1 : 2) || !emit(c, OP_TRUTH, 0) || !emit(c, OP_JUMP, 0)) {
        return false;
    }
    over = c->p->steps - 1u;
    c->p->code[skip].arg = (int32_t)c->p->steps;
    if (!emit_number(c, is_or ? 1.0 : 0.0)) {
        return false;
    }
    c->p->code[over].arg = (int32_t)c->p->steps;
    c->type = TYPE_INT;
    return true;
}

/* Values joined by the signs of one level, the tighter levels inside them. */
static bool value(struct cc *c, int level) {
    if (level > 5) {
        return unary(c);
    }
    if (!value(c, level + 1)) {
        return false;
    }
    while (level_of(kind(c)) == level) {
        uint8_t sign = tokens[c->at++].kind;
        int left = c->type;
        if (level <= 1 ? !logic(c, sign == C_OR) : !(value(c, level + 1) && join(c, op_of(sign), left))) {
            return false;
        }
    }
    return true;
}

/* A value that decides: in round brackets after if, while and repeat. A lone `=` in it is read as `==`, with a hint. */
static bool condition(struct cc *c, uint32_t owner) {
    if (!expect(c, C_OPEN, LOGO_E_MISSING_OPEN, owner) || !value(c, 0)) {
        return false;
    }
    if (kind(c) == C_ASSIGN) {
        if (c->e->kind == LOGO_FINE) {
            *c->e = (struct logo_error){.kind = LOGO_W_ASSIGN_IN_CONDITION, .style = STYLE_C, .line = tokens[c->at].line,
                                        .library = token_from[c->at] == FROM_LIBRARY};
        }
        c->at++;
        if (!value(c, 0) || !emit(c, OP_EQUAL, 0)) {
            return false;
        }
    }
    return expect(c, C_CLOSE, LOGO_E_MISSING_PAREN, owner);
}

/* ── simple statements ───────────────────────────────────────────────── */

/* `name++`, `name--`, `++name`, `--name`: one more or one less. */
static bool step_by_one(struct cc *c, uint32_t name, bool up) {
    struct found f;
    if (!find(c, name, &f)) {
        return fail_unknown_name(c, name);
    }
    c->at += 2;
    if (!load(c, &f) || !emit_number(c, 1.0) || !emit(c, up ? OP_ADD : OP_SUB, 0)) {
        return false;
    }
    c->type = f.type;
    return store(c, &f);
}

/* `name = value` and `name += value` with its three sisters. */
static bool assignment(struct cc *c) {
    uint32_t name = c->at;
    uint8_t sign = tokens[c->at + 1u].kind;
    struct found f;
    if (!find(c, name, &f)) {
        return fail_unknown_name(c, name);
    }
    c->at += 2;
    if (sign == C_ASSIGN) {
        return value(c, 0) && store(c, &f);
    }
    return load(c, &f) && value(c, 0) && join(c, op_of(sign), f.type) && store(c, &f);
}

/* A name with nothing after it that makes a statement: a value left unused, a function without its brackets, or nobody. */
static bool bare_name(struct cc *c) {
    const char *name = letters(c, c->at);
    if (find(c, c->at, &(struct found){0})) {
        return fail_here(c, LOGO_E_UNUSED_VALUE);
    }
    if (words_find_c(name, tokens[c->at].n) != W_NONE || logo_proc_find(c->p, name, tokens[c->at].n) >= 0) {
        return fail_here(c, LOGO_E_MISSING_OPEN);
    }
    return fail_unknown_function(c, c->at);
}

/* A statement that is no keyword's: an assignment, a step by one, or a call. Its `;` is the caller's. */
static bool simple(struct cc *c) {
    uint8_t first = kind(c), second = tokens[c->at + 1u].kind;
    if ((first == C_INCREMENT || first == C_DECREMENT) && second == C_NAME) {
        return step_by_one(c, c->at + 1u, first == C_INCREMENT);
    }
    if (first != C_NAME) {
        return fail_here(c, first == C_OTHER ? LOGO_E_NOT_IN_THIS_C : LOGO_E_UNEXPECTED);
    }
    if (second == C_OPEN) {
        return call(c, false);
    }
    if (second == C_INCREMENT || second == C_DECREMENT) {
        return step_by_one(c, c->at, second == C_INCREMENT);
    }
    if (second >= C_ASSIGN && second <= C_DIV_ASSIGN) {
        return assignment(c);
    }
    return bare_name(c);
}

/* `int a = 1, b;`: each name declared, given its value or 0. Its `;` is the caller's. */
static bool declaration(struct cc *c) {
    int type = type_at(c, c->at);
    struct found f;
    c->p->facts |= FACT_VALUE;
    do {
        uint32_t name = ++c->at;
        if (type == TYPE_VOID || kind(c) != C_NAME || words_find_c(letters(c, name), tokens[name].n) != W_NONE) {
            return fail(c, kind(c) == C_OTHER || kind(c) == C_STAR ? LOGO_E_NOT_IN_THIS_C : LOGO_E_UNEXPECTED, name);
        }
        c->at++;
        c->type = TYPE_INT;
        if (kind(c) == C_ASSIGN ? (c->at++, !value(c, 0)) : !emit_number(c, 0.0)) {
            return false;
        }
        if (!declare_value(c, name, type, &f) || !store(c, &f)) {
            return false;
        }
    } while (kind(c) == C_COMMA);
    return kind(c) == C_OTHER ? fail_here(c, LOGO_E_NOT_IN_THIS_C) : true;
}

/* ── blocks, choices and loops ───────────────────────────────────────── */

/* Statements between curly brackets; what they declare is forgotten at the closing one. */
static bool block(struct cc *c) {
    uint32_t open = c->at++, seen = c->vars;
    if (!enter(c)) {
        return false;
    }
    while (kind(c) != C_CLOSE_BLOCK) {
        if (kind(c) == C_END) {
            return fail(c, LOGO_E_MISSING_CLOSE, open);
        }
        if (!statement(c)) {
            return false;
        }
    }
    c->at++;
    c->depth--;
    c->vars = seen;
    return true;
}

static bool if_statement(struct cc *c) {
    uint32_t owner = c->at++, skip, over;
    c->p->facts |= FACT_CHOICE;
    if (!condition(c, owner) || !emit(c, OP_JUMP_FALSE, 0)) {
        return false;
    }
    skip = c->p->steps - 1u;
    if (!statement(c)) {
        return false;
    }
    c->p->code[skip].arg = (int32_t)c->p->steps;
    if (!is_name(c, c->at, "else")) {
        return true;
    }
    c->at++;
    if (!emit(c, OP_JUMP, 0)) {
        return false;
    }
    over = c->p->steps - 1u;
    c->p->code[skip].arg = (int32_t)c->p->steps;
    if (!statement(c)) {
        return false;
    }
    c->p->code[over].arg = (int32_t)c->p->steps;
    return true;
}

/* A loop opened: `break` and `continue` inside it now mean this one. */
static struct loop *open_loop(struct cc *c, bool counted, int32_t again) {
    struct loop *loop = &c->loop[c->loops < (uint32_t)LOGO_NEST_MAX ? c->loops : (uint32_t)LOGO_NEST_MAX];
    *loop = (struct loop){.counted = counted, .again = again};
    c->loops++;
    return loop;
}

/* A loop closed at the step after it: the jumps of its `break` land here, those of `continue` at `on`. */
static void close_loop(struct cc *c, struct loop *loop, uint32_t on) {
    for (uint32_t i = 0; i < loop->outs; i++) {
        c->p->code[loop->out[i]].arg = (int32_t)c->p->steps;
    }
    for (uint32_t i = 0; i < loop->ons; i++) {
        c->p->code[loop->on[i]].arg = (int32_t)on;
    }
    c->loops--;
}

/* The loop's body, one level deeper. */
static bool loop_body(struct cc *c) {
    bool fine = enter(c) && statement(c);
    c->depth--;
    return fine;
}

static bool while_statement(struct cc *c) {
    uint32_t owner = c->at++, begin = c->p->steps, leave;
    struct loop *loop;
    c->p->facts |= FACT_LOOP | FACT_WHILE;
    if (!condition(c, owner) || !emit(c, OP_JUMP_FALSE, 0)) {
        return false;
    }
    leave = c->p->steps - 1u;
    loop = open_loop(c, false, (int32_t)begin);
    if (!loop_body(c) || !emit(c, OP_JUMP, (int32_t)begin)) {
        return false;
    }
    c->p->code[leave].arg = (int32_t)c->p->steps;
    close_loop(c, loop, begin);
    return true;
}

static bool repeat_statement(struct cc *c) {
    uint32_t owner = c->at++, begin, next;
    struct loop *loop;
    c->p->facts |= FACT_LOOP;
    if (!condition(c, owner) || !emit(c, OP_REPEAT, 0)) {
        return false;
    }
    begin = c->p->steps;
    loop = open_loop(c, true, -1);
    if (!loop_body(c)) {
        return false;
    }
    next = c->p->steps;
    if (!emit(c, OP_NEXT, (int32_t)begin)) {
        return false;
    }
    c->p->code[begin - 1u].arg = (int32_t)c->p->steps;
    close_loop(c, loop, next);
    return true;
}

/* The first part of a `for`: a declaration, a simple statement, or nothing; then its `;`. */
static bool for_first(struct cc *c) {
    if (kind(c) != C_SEMICOLON && !(type_at(c, c->at) != TYPE_NONE ? declaration(c) : simple(c))) {
        return false;
    }
    return semicolon(c);
}

/* The other two parts: the step is written before the test, so that `continue` can go to it. */
static bool for_rest(struct cc *c, uint32_t owner, uint32_t *step, uint32_t *leave) {
    uint32_t to_test, test_at = c->at, after_test;
    int32_t rounds = 0;
    for (; kind(c) != C_END && rounds >= 0 && !(kind(c) == C_SEMICOLON && rounds == 0); c->at++) {
        rounds += kind(c) == C_OPEN ? 1 : kind(c) == C_CLOSE ? -1 : 0;
    }
    after_test = c->at;
    if (!expect(c, C_SEMICOLON, LOGO_E_MISSING_SEMICOLON, owner) || !emit(c, OP_JUMP, 0)) {
        return false;
    }
    to_test = c->p->steps - 1u, *step = c->p->steps;
    if ((kind(c) != C_CLOSE && !simple(c)) || !expect(c, C_CLOSE, LOGO_E_MISSING_PAREN, owner)) {
        return false;
    }
    c->p->code[to_test].arg = (int32_t)c->p->steps;
    *leave = c->at, c->at = test_at;
    if (!(test_at == after_test ? emit_number(c, 1.0) : value(c, 0)) || c->at != after_test) {
        return c->e->kind > LOGO_FINE && c->e->kind != LOGO_W_ASSIGN_IN_CONDITION ? false : fail_here(c, LOGO_E_UNEXPECTED);
    }
    return true;
}

static bool for_statement(struct cc *c) {
    uint32_t owner = c->at++, seen = c->vars, step = 0, body_at = 0, leave;
    struct loop *loop;
    c->p->facts |= FACT_LOOP;
    if (!expect(c, C_OPEN, LOGO_E_MISSING_OPEN, owner) || !for_first(c) || !for_rest(c, owner, &step, &body_at)) {
        return false;
    }
    c->at = body_at;
    if (!emit(c, OP_JUMP_FALSE, 0)) {
        return false;
    }
    leave = c->p->steps - 1u;
    loop = open_loop(c, false, (int32_t)step);
    if (!loop_body(c) || !emit(c, OP_JUMP, (int32_t)step)) {
        return false;
    }
    c->p->code[leave].arg = (int32_t)c->p->steps;
    close_loop(c, loop, step);
    c->vars = seen;
    return true;
}

/* `break` and `continue`: a jump out of, or on in, the loop they stand in. */
static bool leave_statement(struct cc *c, bool is_break) {
    struct loop *loop = c->loops > 0 && c->loops <= (uint32_t)LOGO_NEST_MAX ? &c->loop[c->loops - 1u] : NULL;
    uint32_t *jumps = loop == NULL ? NULL : is_break ? loop->out : loop->on;
    uint32_t *count = loop == NULL ? NULL : is_break ? &loop->outs : &loop->ons;
    uint32_t word = c->at++;
    if (loop == NULL) {
        return fail(c, LOGO_E_BREAK_OUTSIDE, word);
    }
    if (is_break && loop->counted && !emit(c, OP_UNLOOP, 0)) {
        return false;
    }
    if (*count >= LOOP_JUMPS || !emit(c, OP_JUMP, is_break ? 0 : loop->again)) {
        return *count >= LOOP_JUMPS ? fail(c, LOGO_E_TOO_BIG, word) : false;
    }
    if (is_break || loop->again < 0) {
        jumps[(*count)++] = c->p->steps - 1u;
    }
    return semicolon(c);
}

static bool break_statement(struct cc *c) {
    return leave_statement(c, true);
}

static bool continue_statement(struct cc *c) {
    return leave_statement(c, false);
}

static bool return_statement(struct cc *c) {
    uint32_t word = c->at++;
    int gives = c->fn >= 0 ? c->p->proc[c->fn].gives : TYPE_VOID;
    if (c->fn < 0) {
        return fail(c, LOGO_E_STOP_OUTSIDE, word);
    }
    if (kind(c) == C_SEMICOLON) {
        c->at++;
        return emit(c, OP_RETURN, 0);
    }
    if (!value(c, 0) || (gives == TYPE_INT && c->type != TYPE_INT && !emit(c, OP_TRUNCATE, 0))) {
        return false;
    }
    return emit(c, OP_OUTPUT, 0) && semicolon(c);
}

/* ── functions ───────────────────────────────────────────────────────── */

/* The function's inputs made its first values, in the order they are written. */
static bool take_params(struct cc *c, uint32_t owner) {
    struct found f;
    c->at += 3;
    c->at += is_name(c, c->at, "void") ? 1u : 0u;
    while (kind(c) != C_CLOSE) {
        int type = type_at(c, c->at);
        if (!declare_value(c, c->at + 1u, type, &f)) {
            return false;
        }
        c->at += tokens[c->at + 2u].kind == C_COMMA ? 3u : 2u;
    }
    c->at++;
    return kind(c) == C_OPEN_BLOCK || fail(c, LOGO_E_MISSING_OPEN, owner + 1u);
}

/* A function where it stands: its body is compiled here and jumped over. */
static bool function(struct cc *c) {
    uint32_t owner = c->at, jump = c->p->steps;
    int proc = logo_proc_find(c->p, letters(c, owner + 1u), tokens[owner + 1u].n);
    if (c->fn >= 0 || c->depth > 0 || proc < 0) {
        return fail(c, LOGO_E_TO_INSIDE, owner + 1u);
    }
    c->fn = proc, c->vars = c->slots = 0;
    if (!emit(c, OP_JUMP, 0) || !take_params(c, owner)) {
        return false;
    }
    c->p->proc[proc].entry = (int32_t)c->p->steps;
    if (!emit(c, OP_RESERVE, 0) || !block(c) || !emit(c, OP_RETURN, 0)) {
        return false;
    }
    c->p->code[c->p->proc[proc].entry].arg = (int32_t)(c->slots - c->p->proc[proc].params);
    c->p->code[jump].arg = (int32_t)c->p->steps;
    c->fn = -1, c->vars = c->slots = 0;
    return true;
}

/* ── statements ──────────────────────────────────────────────────────── */

typedef bool (*statement_fn)(struct cc *);

struct keyword {
    const char *word;
    statement_fn compile; /* NULL: a word of real C that this style has no use for */
};

static const struct keyword keywords[] = {
    {"if", if_statement}, {"for", for_statement}, {"while", while_statement}, {"repeat", repeat_statement},
    {"break", break_statement}, {"continue", continue_statement}, {"return", return_statement},
    {"do", NULL}, {"switch", NULL}, {"case", NULL}, {"goto", NULL}, {"struct", NULL}, {"char", NULL},
    {"long", NULL}, {"short", NULL}, {"unsigned", NULL}, {"const", NULL}, {"typedef", NULL}, {"sizeof", NULL},
    {"static", NULL}, {"enum", NULL}, {"union", NULL},
};

/* The keyword a statement begins with, or NULL. */
static const struct keyword *keyword_at(const struct cc *c) {
    for (uint32_t i = 0; i < sizeof keywords / sizeof keywords[0]; i++) {
        if (is_name(c, c->at, keywords[i].word)) {
            return &keywords[i];
        }
    }
    return NULL;
}

static bool statement(struct cc *c) {
    const struct keyword *keyword = keyword_at(c);
    if (keyword != NULL) {
        return keyword->compile != NULL ? keyword->compile(c) : fail_here(c, LOGO_E_NOT_IN_THIS_C);
    }
    if (kind(c) == C_OPEN_BLOCK) {
        return block(c);
    }
    if (kind(c) == C_SEMICOLON) {
        c->at++;
        return true;
    }
    if (begins_function(c, c->at)) {
        return function(c);
    }
    if (is_name(c, c->at, "else") || kind(c) == C_CLOSE_BLOCK) {
        return fail_here(c, kind(c) == C_CLOSE_BLOCK ? LOGO_E_STRAY_CLOSE : LOGO_E_UNEXPECTED);
    }
    return (type_at(c, c->at) != TYPE_NONE ? declaration(c) : simple(c)) && semicolon(c);
}

/* `main`, when the program has one with no inputs and did not call it itself, runs last. */
static bool call_main(struct cc *c) {
    int proc = logo_proc_find(c->p, "main", 4);
    if (proc < 0 || c->main_called || c->p->proc[proc].library || c->p->proc[proc].params != 0) {
        return true;
    }
    c->p->proc[proc].called = true;
    return emit(c, OP_CALL, proc);
}

bool logo_compile_c(struct logo_program *p, const char *library, const char *text, struct logo_error *e) {
    static struct cc c;
    c = (struct cc){.p = p, .e = e, .fn = -1};
    *e = (struct logo_error){.kind = LOGO_FINE, .style = STYLE_C};
    build_begin(p);
    if (!gather(&c, FROM_LIBRARY, library) || !gather(&c, FROM_TEXT, text) || !declare_all(&c)) {
        return false;
    }
    while (kind(&c) != C_END) {
        if (!statement(&c)) {
            p->steps = 0;
            return false;
        }
    }
    return call_main(&c) && build_step(p, OP_HALT, 0, 0);
}
