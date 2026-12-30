#include <string.h>

#include "program.h"

void build_lower(char *out, const char *from, uint32_t n) {
    n = n > LEX_WORD_MAX ? LEX_WORD_MAX : n;
    for (uint32_t i = 0; i < n; i++) {
        out[i] = from[i] >= 'A' && from[i] <= 'Z' ? (char)(from[i] + ('a' - 'A')) : from[i];
    }
    out[n] = '\0';
}

void logo_program_reset(struct logo_program *p) {
    memset(p, 0, sizeof *p);
}

void build_begin(struct logo_program *p) {
    p->steps = p->numbers = p->procs = p->facts = 0;
}

bool build_step(struct logo_program *p, enum logo_op op, int32_t arg, uint16_t line) {
    if (p->steps >= LOGO_CODE_MAX) {
        return false;
    }
    p->code[p->steps++] = (struct logo_step){.op = (uint8_t)op, .line = line, .arg = arg};
    return true;
}

int logo_proc_find(const struct logo_program *p, const char *name, uint32_t n) {
    for (uint32_t i = 0; i < p->procs; i++) {
        if (words_same(name, n, p->proc[i].name)) {
            return (int)i;
        }
    }
    return -1;
}

int build_name(struct logo_program *p, const char *name, uint32_t n) {
    for (uint32_t i = 0; i < p->names; i++) {
        if (words_same(name, n, p->name[i])) {
            return (int)i;
        }
    }
    if (p->names >= LOGO_NAMES_MAX || n == 0 || n > LEX_WORD_MAX) {
        return -1;
    }
    build_lower(p->name[p->names], name, n);
    p->name_type[p->names] = 0;
    return (int)p->names++;
}

int build_text(struct logo_program *p, const char *text, uint32_t n) {
    for (uint32_t at = 0; at < p->pooled; at += (uint32_t)strlen(p->pool + at) + 1u) {
        if (strlen(p->pool + at) == n && memcmp(p->pool + at, text, n) == 0) {
            return (int)at;
        }
    }
    if (n >= LOGO_POOL_MAX || p->pooled + n + 1u > LOGO_POOL_MAX || memchr(text, '\0', n) != NULL) {
        return -1;
    }
    memcpy(p->pool + p->pooled, text, n);
    p->pool[p->pooled + n] = '\0';
    p->pooled += n + 1u;
    return (int)(p->pooled - n - 1u);
}

int build_number(struct logo_program *p, double value) {
    for (uint32_t i = 0; i < p->numbers; i++) {
        if (p->number[i] == value) {
            return (int)i;
        }
    }
    if (p->numbers >= LOGO_NUMBERS_MAX) {
        return -1;
    }
    p->number[p->numbers] = value;
    return (int)p->numbers++;
}

int build_proc(struct logo_program *p, const char *name, uint32_t n) {
    if (p->procs >= LOGO_PROCS_MAX) {
        return -1;
    }
    p->proc[p->procs] = (struct logo_proc){.entry = -1};
    build_lower(p->proc[p->procs].name, name, n);
    return (int)p->procs++;
}

bool logo_compile_as(enum logo_style style, struct logo_program *p, const char *library, const char *text,
                     struct logo_error *e) {
    return style == STYLE_C ? logo_compile_c(p, library, text, e) : logo_compile(p, library, text, e);
}
