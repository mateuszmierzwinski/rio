/* ksyms — which function an address of the kernel belongs to (plan K3.7).
 *
 * The table is made from a first link of the same kernel (toolchain/ksyms.sh)
 * and put into the second one's read-only data. `.text` comes first in the
 * image, so adding the table moves no function; `text_end` is kept to check
 * that, because a wrong name is worse than none. Pure: the caller gives the
 * table. */
#ifndef MINIKERN_CORE_KSYMS_H
#define MINIKERN_CORE_KSYMS_H

#include <stdbool.h>
#include <stdint.h>

struct ksym {
    uint32_t at;   /* from the image's first byte */
    uint32_t name; /* from the first byte of the names */
};

struct ksyms {
    uint64_t base;     /* where the image's first byte is */
    uint32_t text_end; /* the end of the code, from there */
    uint32_t count;
    const struct ksym *entries; /* by rising address */
    const char *names;
};

/* The function that holds `address` and how far into it that is. False when
 * the address is outside the code or the table is empty. */
bool ksyms_find(const struct ksyms *t, uint64_t address, const char **name, uint32_t *offset);

#endif
