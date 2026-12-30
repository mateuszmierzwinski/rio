/* keyset: a set of the characters a keyboard types (ASCII 32 to 126), as
 * the lessons use it: the keys taught so far, the keys a text asks for.
 * Pure. */
#ifndef RIO_TYPING_KEYSET_H
#define RIO_TYPING_KEYSET_H

#include <stdbool.h>
#include <stdint.h>

#define KEYSET_FIRST 32
#define KEYSET_LAST 126
#define KEYSET_CODES 128u /* room for a table with one place a character */

struct keyset {
    uint64_t bits[2];
};

/* Whether a character is one a keyboard types: a space up to the tilde. */
bool keyset_is_key(char ch);

/* The character put into the set; anything that is no key is left out. */
void keyset_add(struct keyset *set, char ch);

/* Every key of the text put into the set. NULL adds nothing. */
void keyset_add_text(struct keyset *set, const char *text);

bool keyset_has(const struct keyset *set, char ch);

/* Whether every character of the text is in the set. False for a text
 * with anything that is no key in it, and for NULL. */
bool keyset_covers(const struct keyset *set, const char *text);

/* How many keys the set holds. */
uint32_t keyset_count(const struct keyset *set);

#endif
