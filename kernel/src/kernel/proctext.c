#include "kernel/proctext.h"

#include <stdarg.h>

#include "lib/kfmt.h"

static void put_char(void *ctx, char c) {
    struct text *t = ctx;
    if (t->at + 1u < t->room) {
        t->out[t->at++] = c;
    }
}

void put(struct text *t, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    (void)kfmt_vformat(put_char, t, fmt, ap);
    va_end(ap);
}
