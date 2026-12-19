/* kdl_break — the bytes that call the kernel debugger from its UART (K3.2).
 *
 * A host breaks into KDL by sending a sequence nobody types and no program's
 * protocol sends: Ctrl-] twice, then "kdl". `minikern.kdlbreak=<hex>` gives
 * another, two digits a byte, 2 to KDL_BREAK_MAX of them; `off` gives none.
 *
 * Every byte received goes through `kdl_break_byte`, and through to the
 * terminal as well: a sequence that is begun and not finished loses nothing.
 * Pure, host-tested (kdl_break_test). */
#ifndef MINIKERN_CORE_KDL_BREAK_H
#define MINIKERN_CORE_KDL_BREAK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KDL_BREAK_MAX 8u

struct kdl_break {
    uint8_t want[KDL_BREAK_MAX];
    uint8_t last[KDL_BREAK_MAX]; /* the newest at the end of the first `length` */
    uint32_t length;             /* 0: there is no way in */
};

/* The default sequence. */
void kdl_break_default(struct kdl_break *b);

/* Takes the option's text (len bytes, not terminated). False, and the
 * default kept, for one that is not a sequence. */
bool kdl_break_configure(struct kdl_break *b, const char *text, size_t len);

/* One received byte: whether it completes the sequence. */
bool kdl_break_byte(struct kdl_break *b, uint8_t byte);

#endif
