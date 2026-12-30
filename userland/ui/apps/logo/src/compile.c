#include "program.h"

#include <string.h>

#include "suggest.h"

enum { FROM_TEXT = 0, FROM_LIBRARY = 1 };

struct compiler {
    struct logo_program *p;
    struct logo_error *e;
    const char *source[2]; /* FROM_TEXT, FROM_LIBRARY */
    uint32_t at, count;    /* the token being read; how many there are */
    uint32_t owner;        /* the token of the word whose inputs are being read */
    int32_t proc;          /* the taught word whose body is being compiled, or -1 */
    int32_t depth;         /* brackets and values inside one another */
};

static struct lex_token tokens[LOGO_TOKENS_MAX + 1u];
static uint8_t token_from[LOGO_TOKENS_MAX + 1u];

static bool statement(struct compiler *c);
static bool climb(struct compiler *c, int level);

/* ── tokens, faults, the tables ──────────────────────────────────────── */

static const struct lex_token *cur(const struct compiler *c) {
    return &tokens[c->at];
}

static const char *letters(const struct compiler *c, uint32_t token) {
    return c->source[token_from[token]] + tokens[token].at;
}

/* The first mistake is kept with the token it is about. Always false, for `return fail(...)`. */
static bool fail(struct compiler *c, enum logo_error_kind kind, uint32_t token) {
    if (c->e->kind == LOGO_FINE) {
        c->e->kind = kind;
        c->e->line = tokens[token].line;
        c->e->library = token_from[token] == FROM_LIBRARY;
        build_lower(c->e->word, letters(c, token), tokens[token].kind == LEX_END ? 0 : tokens[token].n);
    }
    return false;
}

static bool fail_here(struct compiler *c, enum logo_error_kind kind) {
    return fail(c, kind, c->at);
}

static bool emit(struct compiler *c, enum logo_op op, int32_t arg, uint16_t line) {
    return build_step(c->p, op, arg, line) || fail_here(c, LOGO_E_TOO_BIG);
}

/* A name's number, the name added when it is new. -1, the fault kept, when the table is full. */
static int intern(struct compiler *c, uint32_t token) {
    int name = build_name(c->p, letters(c, token), tokens[token].n);
    if (name < 0) {
        (void)fail(c, LOGO_E_TOO_MANY_NAMES, token);
    }
    return name;
}

/* Where `n` bytes of text lie in the pool, added when they are new. -1, the fault kept, when it is full. */
static int pooled(struct compiler *c, const char *text, uint32_t n) {
    int at = build_text(c->p, text, n);
    if (at < 0) {
        (void)fail_here(c, LOGO_E_TOO_BIG);
    }
    return at;
}

/* Where a number lies in the number table, added when it is new. -1 when the table is full. */
static int numbered(struct compiler *c, double value) {
    int at = build_number(c->p, value);
    if (at < 0) {
        (void)fail_here(c, LOGO_E_TOO_BIG);
    }
    return at;
}

/* ── the texts cut into tokens ───────────────────────────────────────── */

static bool is_word(const struct compiler *c, uint32_t token, enum logo_word word) {
    return tokens[token].kind == LEX_WORD && words_find(letters(c, token), tokens[token].n) == word;
}

/* One token kept. From the library only what stands between `to` and `end` is. */
static bool keep(struct compiler *c, int from, const struct lex_token *t, bool *inside) {
    uint32_t at = c->count;
    if (at >= LOGO_TOKENS_MAX) {
        tokens[at] = *t, token_from[at] = (uint8_t)from;
        return fail(c, LOGO_E_TEXT_TOO_LONG, at);
    }
    tokens[at] = *t, token_from[at] = (uint8_t)from;
    *inside = *inside || is_word(c, at, W_TO);
    c->count += from == FROM_TEXT || *inside ? 1u : 0u;
    *inside = *inside && !is_word(c, at, W_END);
    return true;
}

/* A text that is no token at some place: said as the mistake it is. */
static bool fail_lex(struct compiler *c, int from, const struct lex *l, const struct lex_token *t) {
    static const enum logo_error_kind kinds[] = {[LEX_WORD_TOO_LONG] = LOGO_E_WORD_TOO_LONG, [LEX_STRAY_BYTE] = LOGO_E_STRAY_BYTE,
                                                 [LEX_NUMBER_WITH_LETTERS] = LOGO_E_NUMBER_WITH_LETTERS};
    tokens[c->count] = *t, token_from[c->count] = (uint8_t)from;
    if (t->kind == LEX_END) {
        tokens[c->count].kind = LEX_WORD;
    }
    return fail(c, kinds[l->fault], c->count);
}

/* All of one text's tokens after those already there. */
static bool gather(struct compiler *c, int from, const char *text) {
    size_t n = text != NULL ? strnlen(text, LOGO_TEXT_MAX + 1u) : 0;
    struct lex l;
    struct lex_token t;
    bool inside = false;
    c->source[from] = text != NULL ? text : "";
    if (n > LOGO_TEXT_MAX) {
        tokens[c->count] = (struct lex_token){.kind = LEX_END}, token_from[c->count] = (uint8_t)from;
        return fail(c, LOGO_E_TEXT_TOO_LONG, c->count);
    }
    lex_begin(&l, c->source[from], n);
    for (;;) {
        if (!lex_next(&l, &t)) {
            return fail_lex(c, from, &l, &t);
        }
        if (t.kind == LEX_END) {
            tokens[c->count] = t, token_from[c->count] = (uint8_t)from;
            return true;
        }
        if (!keep(c, from, &t, &inside)) {
            return false;
        }
    }
}

/* ── the words taught, found before anything is compiled ─────────────── */

/* The inputs named after a taught word's name, each kept as a name. */
static bool declare_params(struct compiler *c, struct logo_proc *proc, uint32_t at) {
    for (; tokens[at].kind == LEX_NAME; at++) {
        int name = intern(c, at);
        if (name < 0) {
            return false;
        }
        if (proc->params >= LOGO_PARAMS_MAX) {
            return fail(c, LOGO_E_TOO_MANY_PARAMS, at);
        }
        proc->param[proc->params++] = (uint16_t)name;
    }
    return true;
}

/* The taught word whose `to` stands at token `at`, put in the table with its inputs. */
static bool declare(struct compiler *c, uint32_t at) {
    const struct lex_token *name = &tokens[at + 1u];
    int made;
    if (name->kind != LEX_WORD) {
        return fail(c, LOGO_E_TO_NO_NAME, at);
    }
    if (words_find(letters(c, at + 1u), name->n) != W_NONE) {
        return fail(c, LOGO_E_TO_TAKEN, at + 1u);
    }
    if (logo_proc_find(c->p, letters(c, at + 1u), name->n) >= 0) {
        return fail(c, LOGO_E_TO_TWICE, at + 1u);
    }
    made = build_proc(c->p, letters(c, at + 1u), name->n);
    if (made < 0) {
        return fail(c, LOGO_E_TOO_MANY_PROCS, at + 1u);
    }
    c->p->proc[made].line = name->line;
    c->p->proc[made].library = token_from[at] == FROM_LIBRARY;
    return declare_params(c, &c->p->proc[made], at + 2u);
}

static bool declare_all(struct compiler *c) {
    for (uint32_t at = 0; at < c->count; at++) {
        if (is_word(c, at, W_TO) && !declare(c, at)) {
            return false;
        }
    }
    return true;
}

/* ── values ──────────────────────────────────────────────────────────── */

/* One level deeper into brackets or a value. False past the bound. */
static bool enter(struct compiler *c) {
    return ++c->depth <= LOGO_NEST_MAX || fail_here(c, LOGO_E_TOO_NESTED);
}

/* The slot of a taught word's input that has this name, or -1. */
static int local_slot(const struct compiler *c, int name) {
    const struct logo_proc *proc = c->proc >= 0 ? &c->p->proc[c->proc] : NULL;
    for (uint32_t i = 0; proc != NULL && i < proc->params; i++) {
        if (proc->param[i] == name) {
            return (int)i;
        }
    }
    return -1;
}

/* `count` values read as the inputs of the word at token `owner`. */
static bool inputs(struct compiler *c, uint32_t owner, uint32_t count) {
    for (uint32_t i = 0; i < count; i++) {
        c->owner = owner;
        if (!climb(c, 0)) {
            return false;
        }
    }
    return true;
}

/* A taught word called with its inputs; `op` says whether a value is wanted back. */
static bool call(struct compiler *c, int proc, enum logo_op op) {
    uint32_t token = c->at++;
    if (!inputs(c, token, c->p->proc[proc].params)) {
        return false;
    }
    c->p->proc[proc].called = true;
    c->p->proc[proc].calls_itself = c->p->proc[proc].calls_itself || proc == c->proc;
    return emit(c, op, proc, tokens[token].line);
}

/* A word nobody knows: said with the known word nearest to it, if one is near. */
static bool fail_unknown(struct compiler *c, uint32_t token) {
    struct suggest_best best = {NULL, 0};
    const char *typed = letters(c, token);
    for (uint32_t w = W_NONE + 1u; w < W_COUNT; w++) {
        suggest_weigh(&best, typed, tokens[token].n, words_info((enum logo_word)w)->name);
        suggest_weigh(&best, typed, tokens[token].n, words_info((enum logo_word)w)->alias);
    }
    for (uint32_t i = 0; i < c->p->procs; i++) {
        suggest_weigh(&best, typed, tokens[token].n, c->p->proc[i].name);
    }
    (void)fail(c, LOGO_E_UNKNOWN_WORD, token);
    if (best.word != NULL && c->e->hint[0] == '\0') {
        build_lower(c->e->hint, best.word, (uint32_t)strlen(best.word));
    }
    return false;
}

/* A word where a value is wanted: an operation, or a taught word that outputs. */
static bool word_value(struct compiler *c) {
    uint32_t token = c->at;
    enum logo_word word = words_find(letters(c, token), tokens[token].n);
    int proc = logo_proc_find(c->p, letters(c, token), tokens[token].n);
    if (word == W_NONE) {
        return proc >= 0 ? call(c, proc, OP_CALL_VALUE) : fail_unknown(c, token);
    }
    if (words_info(word)->kind != WORD_OPERATION) {
        return fail(c, word == W_END ? LOGO_E_MISSING_INPUT : LOGO_E_NO_VALUE_FROM, word == W_END ? c->owner : token);
    }
    c->at++;
    return inputs(c, token, words_info(word)->inputs) && emit(c, OP_PRIM, (int32_t)word, tokens[token].line);
}

/* A list written out, [like this one]: its words kept as one text, a space between each two. */
static bool list_value(struct compiler *c) {
    char text[512];
    uint32_t n = 0, open = c->at++, nested = 1;
    int at;
    for (; nested > 0; c->at++) {
        const struct lex_token *t = cur(c);
        nested += t->kind == LEX_OPEN_LIST ? 1u : 0u;
        nested -= t->kind == LEX_CLOSE_LIST ? 1u : 0u;
        if (t->kind == LEX_END || nested > (uint32_t)LOGO_NEST_MAX) {
            return fail(c, t->kind == LEX_END ? LOGO_E_MISSING_CLOSE : LOGO_E_TOO_NESTED, open);
        }
        if (nested > 0 && n + t->n + 2u < sizeof text) {
            text[n] = ' ';
            n += n > 0 ? 1u : 0u;
            memcpy(text + n, letters(c, c->at), t->n);
            n += t->n;
        }
    }
    at = pooled(c, text, n);
    return at >= 0 && emit(c, OP_LIST, at, tokens[open].line);
}

/* A value in round brackets. */
static bool bracketed_value(struct compiler *c) {
    uint32_t open = c->at++;
    if (!climb(c, 0)) {
        return false;
    }
    if (cur(c)->kind != LEX_CLOSE) {
        return fail(c, LOGO_E_MISSING_PAREN, open);
    }
    c->at++;
    return true;
}

/* A number, a "word or a :name, each one step. */
static bool plain_value(struct compiler *c) {
    uint32_t token = c->at++;
    const struct lex_token *t = &tokens[token];
    int at, slot;
    if (t->kind == LEX_NUMBER) {
        at = numbered(c, t->number);
        return at >= 0 && emit(c, OP_NUMBER, at, t->line);
    }
    if (t->kind == LEX_QUOTED) {
        at = pooled(c, letters(c, token), t->n);
        return at >= 0 && emit(c, OP_WORD, at, t->line);
    }
    at = intern(c, token);
    slot = at >= 0 ? local_slot(c, at) : -1;
    return at >= 0 && emit(c, slot >= 0 ? OP_LOCAL : OP_GLOBAL, slot >= 0 ? slot : at, t->line);
}

/* The smallest value: by what its first token is. */
static bool primary(struct compiler *c) {
    switch (cur(c)->kind) {
    case LEX_NUMBER:
    case LEX_QUOTED:
    case LEX_NAME:
        return plain_value(c);
    case LEX_WORD:
        return word_value(c);
    case LEX_OPEN:
        return bracketed_value(c);
    case LEX_OPEN_LIST:
        return list_value(c);
    default:
        return fail(c, LOGO_E_MISSING_INPUT, c->owner);
    }
}

/* A value with any minus signs before it. */
static bool unary(struct compiler *c) {
    uint16_t line = cur(c)->line;
    bool negative = cur(c)->kind == LEX_MINUS, fine;
    if (!enter(c)) {
        return false;
    }
    c->at += negative ? 1u : 0u;
    fine = negative ? unary(c) && emit(c, OP_NEG, 0, line) : primary(c);
    c->depth--;
    return fine;
}

/* How tightly a sign binds: comparisons 0, plus and minus 1, times and divide 2; -1 for what is no sign. */
static int level_of(uint8_t kind) {
    static const int8_t levels[] = {[LEX_PLUS] = 1, [LEX_MINUS] = 1, [LEX_STAR] = 2, [LEX_SLASH] = 2,
                                    [LEX_LESS] = 0, [LEX_GREATER] = 0, [LEX_EQUAL] = 0};
    return kind >= LEX_PLUS && kind <= LEX_EQUAL ? levels[kind] : -1;
}

static enum logo_op op_of(uint8_t kind) {
    static const uint8_t ops[] = {[LEX_PLUS] = OP_ADD, [LEX_MINUS] = OP_SUB, [LEX_STAR] = OP_MUL, [LEX_SLASH] = OP_DIV,
                                  [LEX_LESS] = OP_LESS, [LEX_GREATER] = OP_GREATER, [LEX_EQUAL] = OP_EQUAL};
    return (enum logo_op)ops[kind];
}

/* A minus with a space before it and none after begins a new value: `setxy 10 -5` is two values. */
static bool begins_a_value(const struct lex_token *t) {
    return t->kind == LEX_MINUS && t->space_before && !t->space_after;
}

/* Values joined by the signs of one level, the tighter levels inside them. */
static bool climb(struct compiler *c, int level) {
    if (level > 2) {
        return unary(c);
    }
    if (!climb(c, level + 1)) {
        return false;
    }
    while (level_of(cur(c)->kind) == level && !begins_a_value(cur(c))) {
        const struct lex_token *sign = &tokens[c->at++];
        if (!climb(c, level + 1) || !emit(c, op_of(sign->kind), 0, sign->line)) {
            return false;
        }
    }
    return true;
}

/* ── the forms ───────────────────────────────────────────────────────── */

/* Statements in square brackets. */
static bool block(struct compiler *c, uint32_t owner) {
    uint32_t open = c->at;
    if (cur(c)->kind != LEX_OPEN_LIST) {
        return fail(c, LOGO_E_MISSING_OPEN, owner);
    }
    if (!enter(c)) {
        return false;
    }
    for (c->at++; cur(c)->kind != LEX_CLOSE_LIST;) {
        if (cur(c)->kind == LEX_END || is_word(c, c->at, W_END)) {
            return fail(c, LOGO_E_MISSING_CLOSE, open);
        }
        if (!statement(c)) {
            return false;
        }
    }
    c->at++;
    c->depth--;
    return true;
}

static bool repeat_form(struct compiler *c) {
    uint32_t token = c->at++, begin;
    if (!inputs(c, token, 1) || !emit(c, OP_REPEAT, 0, tokens[token].line)) {
        return false;
    }
    begin = c->p->steps;
    if (!block(c, token) || !emit(c, OP_NEXT, (int32_t)begin, tokens[token].line)) {
        return false;
    }
    c->p->code[begin - 1u].arg = (int32_t)c->p->steps;
    return true;
}

static bool if_form(struct compiler *c) {
    uint32_t token = c->at++, jump;
    if (!inputs(c, token, 1) || !emit(c, OP_JUMP_FALSE, 0, tokens[token].line)) {
        return false;
    }
    jump = c->p->steps - 1u;
    if (!block(c, token)) {
        return false;
    }
    c->p->code[jump].arg = (int32_t)c->p->steps;
    return true;
}

static bool ifelse_form(struct compiler *c) {
    uint32_t token = c->at++, jump_false, jump_over;
    if (!inputs(c, token, 1) || !emit(c, OP_JUMP_FALSE, 0, tokens[token].line)) {
        return false;
    }
    jump_false = c->p->steps - 1u;
    if (!block(c, token) || !emit(c, OP_JUMP, 0, tokens[token].line)) {
        return false;
    }
    jump_over = c->p->steps - 1u;
    c->p->code[jump_false].arg = (int32_t)c->p->steps;
    if (!block(c, token)) {
        return false;
    }
    c->p->code[jump_over].arg = (int32_t)c->p->steps;
    return true;
}

/* The body of a taught word, up to its `end`. */
static bool to_body(struct compiler *c, uint32_t token) {
    while (!is_word(c, c->at, W_END)) {
        if (cur(c)->kind == LEX_END) {
            return fail(c, LOGO_E_MISSING_END, token + 1u);
        }
        if (!statement(c)) {
            return false;
        }
    }
    c->at++;
    return emit(c, OP_RETURN, 0, tokens[c->at - 1u].line);
}

/* `to name :input ... end`: the body is compiled where it stands and jumped over. */
static bool to_form(struct compiler *c) {
    uint32_t token = c->at, jump = c->p->steps;
    int proc = logo_proc_find(c->p, letters(c, token + 1u), tokens[token + 1u].n);
    if (c->proc >= 0 || c->depth > 0 || proc < 0) {
        return fail(c, LOGO_E_TO_INSIDE, token);
    }
    if (!emit(c, OP_JUMP, 0, tokens[token].line)) {
        return false;
    }
    for (c->at += 2; cur(c)->kind == LEX_NAME; c->at++) {
    }
    c->p->proc[proc].entry = (int32_t)c->p->steps;
    c->proc = proc;
    if (!to_body(c, token)) {
        return false;
    }
    c->proc = -1;
    c->p->code[jump].arg = (int32_t)c->p->steps;
    return true;
}

static bool end_form(struct compiler *c) {
    return fail_here(c, LOGO_E_STRAY_END);
}

static bool stop_form(struct compiler *c) {
    uint32_t token = c->at++;
    return c->proc >= 0 ? emit(c, OP_RETURN, 0, tokens[token].line) : fail(c, LOGO_E_STOP_OUTSIDE, token);
}

static bool output_form(struct compiler *c) {
    uint32_t token = c->at++;
    if (c->proc < 0) {
        return fail(c, LOGO_E_STOP_OUTSIDE, token);
    }
    return inputs(c, token, 1) && emit(c, OP_OUTPUT, 0, tokens[token].line);
}

/* `make "name value`: into the taught word's own input of that name, or the name everybody shares. */
static bool make_form(struct compiler *c) {
    uint32_t token = c->at++, named = c->at;
    int name, slot;
    if (cur(c)->kind != LEX_QUOTED || cur(c)->n == 0) {
        return fail(c, LOGO_E_MAKE_NAME, token);
    }
    name = intern(c, named);
    c->at++;
    if (name < 0 || !inputs(c, token, 1)) {
        return false;
    }
    slot = local_slot(c, name);
    return emit(c, slot >= 0 ? OP_SET_LOCAL : OP_SET_GLOBAL, slot >= 0 ? slot : name, tokens[token].line);
}

static const uint8_t facts_of[W_COUNT] = {[W_REPEAT] = FACT_LOOP, [W_IF] = FACT_CHOICE, [W_IFELSE] = FACT_CHOICE,
                                         [W_MAKE] = FACT_VALUE};

typedef bool (*form_fn)(struct compiler *);

static const form_fn forms[W_COUNT] = {
    [W_REPEAT] = repeat_form, [W_IF] = if_form, [W_IFELSE] = ifelse_form, [W_TO] = to_form,
    [W_END] = end_form, [W_STOP] = stop_form, [W_OUTPUT] = output_form, [W_MAKE] = make_form,
};

/* A known word that begins a statement: a form, or a command with its inputs. */
static bool known_statement(struct compiler *c, enum logo_word word) {
    uint32_t token = c->at;
    const struct logo_word_info *info = words_info(word);
    c->p->facts |= facts_of[word];
    if (forms[word] != NULL) {
        return forms[word](c);
    }
    if (info->kind == WORD_OPERATION) {
        return fail(c, LOGO_E_UNUSED_VALUE, token);
    }
    c->at++;
    return inputs(c, token, info->inputs) && emit(c, OP_PRIM, (int32_t)word, tokens[token].line);
}

static bool statement(struct compiler *c) {
    const struct lex_token *t = cur(c);
    enum logo_word word;
    int proc;
    if (t->kind != LEX_WORD) {
        return fail_here(c, t->kind == LEX_CLOSE_LIST ? LOGO_E_STRAY_CLOSE : LOGO_E_UNUSED_VALUE);
    }
    word = words_find(letters(c, c->at), t->n);
    if (word != W_NONE) {
        return known_statement(c, word);
    }
    proc = logo_proc_find(c->p, letters(c, c->at), t->n);
    return proc >= 0 ? call(c, proc, OP_CALL) : fail_unknown(c, c->at);
}

bool logo_compile(struct logo_program *p, const char *library, const char *text, struct logo_error *e) {
    struct compiler c = {.p = p, .e = e, .proc = -1};
    *e = (struct logo_error){.kind = LOGO_FINE};
    build_begin(p);
    if (!gather(&c, FROM_LIBRARY, library) || !gather(&c, FROM_TEXT, text) || !declare_all(&c)) {
        return false;
    }
    while (cur(&c)->kind != LEX_END) {
        if (!statement(&c)) {
            p->steps = 0;
            return false;
        }
    }
    return emit(&c, OP_HALT, 0, 0);
}
