/* calc — a desk calculator with no window (plan E5.1): the keys pressed go
 * in, the display's text comes out. Pure, and host-tested.
 *
 * **Numbers are decimal**: a whole number of digits and how many of them
 * stand after the point, so 0.1 + 0.2 is 0.3 and nothing of binary floating
 * point is ever seen. The display holds CALC_DIGITS digits, the whole part
 * and the places together; a result with more places is rounded (half away
 * from zero), one whose whole part is longer is a fault.
 *
 * **It works as a desk calculator does**: left to right, with no precedence
 * (2 + 3 x 4 = is 20); = pressed again does the last operation again; an
 * operator pressed after another replaces it. A fault (a division by zero, a
 * result too large) stays on the display until Clear. Nothing is allocated. */
#ifndef RIO_CALC_H
#define RIO_CALC_H

#include <stdbool.h>
#include <stdint.h>

#define CALC_DIGITS 12u /* the display's digits: the whole part's and the places' together */
#define CALC_TEXT 48u   /* room for any text the display shows, its end included */

/* The keys. The digits are their own numbers: CALC_DIGIT_0 + 7 is the 7. */
enum calc_key {
    CALC_DIGIT_0 = 0,
    CALC_DIGIT_9 = 9,
    CALC_POINT,
    CALC_ADD,
    CALC_SUBTRACT,
    CALC_MULTIPLY,
    CALC_DIVIDE,
    CALC_EQUALS,
    CALC_CLEAR,
    CALC_BACKSPACE,
    CALC_SIGN,
    CALC_PERCENT,
    CALC_NO_KEY,
};

enum calc_fault { CALC_FINE, CALC_DIVIDED_BY_ZERO, CALC_TOO_LARGE, CALC_FAULTS };

/* digits / 10^places: {15, 1} is 1.5. As the calculator keeps them: at most
 * CALC_DIGITS digits, no zero at the end of the places. */
struct calc_number {
    int64_t digits;
    uint32_t places;
};

struct calc {
    struct calc_number shown;  /* what the display's number is, typed or worked out */
    struct calc_number held;   /* the left side of the operator that waits */
    struct calc_number again;  /* the right side of the last =, for = pressed again */
    enum calc_key waiting;     /* the operator pressed and not yet worked out, or CALC_NO_KEY */
    enum calc_key last;        /* the operator of the last =, or CALC_NO_KEY */
    enum calc_fault fault;
    bool operand;              /* a number was given since the operator that waits */
    char typed[CALC_TEXT];     /* the number as it is being typed ("1.50"), or "" */
    char text[CALC_TEXT];      /* the display */
};

/* A calculator showing 0, as Clear leaves it. */
void calc_init(struct calc *c);

/* One key pressed. In a fault every key but CALC_CLEAR does nothing; a key
 * that is none (CALC_NO_KEY and beyond) does nothing ever. */
void calc_press(struct calc *c, enum calc_key key);

/* What the display shows: the number, or the fault in words. */
const char *calc_text(const struct calc *c);

/* The key a keyboard's keysym stands for (the digits, . , + - * x / = %,
 * Enter, Escape, Delete and c for Clear, BackSpace, and the keypad's own
 * keysyms), or CALC_NO_KEY. Sign change has no key of the keyboard. */
enum calc_key calc_key_of(uint32_t keysym);

/* a `op` b (CALC_ADD, CALC_SUBTRACT, CALC_MULTIPLY or CALC_DIVIDE) into
 * *out, rounded to the display. CALC_FINE, or the fault with *out untouched;
 * anything that is no operator leaves *out as b. */
enum calc_fault calc_apply(enum calc_key op, struct calc_number a, struct calc_number b, struct calc_number *out);

/* The number as the display writes it: "-0.5", "20", never "-0". */
void calc_number_text(struct calc_number n, char out[CALC_TEXT]);

#endif
