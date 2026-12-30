#include "calc.h"

#include <stdio.h>
#include <string.h>

/* Room to work in: a product of two display numbers, or a dividend moved up
 * by SPARE_PLACES and the divisor's places, stays below 10^38. */
typedef __int128 wide;

#define SPARE_PLACES 14u /* places a quotient is worked out to before it is rounded to the display */

static const char *const fault_words[CALC_FAULTS] = {"", "Cannot divide by zero", "Too large"};

/* ── numbers ───────────────────────────────────────────────────────────── */

static wide ten_to(uint32_t power) {
    wide p = 1;
    while (power-- != 0) {
        p *= 10;
    }
    return p;
}

/* How many digits m is written with; none for 0. */
static uint32_t digits_of(wide m) {
    uint32_t n = 0;
    for (; m != 0; m /= 10) {
        n++;
    }
    return n;
}

/* m without its last `drop` digits, rounded half away from zero. */
static wide rounded(wide m, uint32_t drop) {
    wide unit = ten_to(drop), half = unit / 2;
    return (m < 0 ? m - half : m + half) / unit;
}

/* The same number with no zeros at the end of its places. */
static struct calc_number trimmed(struct calc_number n) {
    while (n.places != 0 && n.digits % 10 == 0) {
        n.digits /= 10, n.places--;
    }
    return n;
}

/* m / 10^places made a number of the display: places it has no room for are
 * rounded away (which may carry into the whole part, so it is looked at
 * again); a whole part longer than the display is CALC_TOO_LARGE. */
static enum calc_fault fit(wide m, uint32_t places, struct calc_number *out) {
    for (;;) {
        uint32_t have = digits_of(m), whole = have > places ? have - places : 1u;
        if (whole > CALC_DIGITS) {
            return CALC_TOO_LARGE;
        }
        if (places <= CALC_DIGITS - whole) {
            break;
        }
        m = rounded(m, places - (CALC_DIGITS - whole));
        places = CALC_DIGITS - whole;
    }
    *out = trimmed((struct calc_number){(int64_t)m, places});
    return CALC_FINE;
}

/* a + b, or a - b with `sign` -1: both brought to the longer one's places. */
static enum calc_fault sum(struct calc_number a, struct calc_number b, int sign, struct calc_number *out) {
    uint32_t places = a.places > b.places ? a.places : b.places;
    wide left = (wide)a.digits * ten_to(places - a.places), right = (wide)b.digits * ten_to(places - b.places);
    return fit(left + sign * right, places, out);
}

static enum calc_fault quotient(struct calc_number a, struct calc_number b, struct calc_number *out) {
    if (b.digits == 0) {
        return CALC_DIVIDED_BY_ZERO;
    }
    return fit((wide)a.digits * ten_to(SPARE_PLACES + b.places) / b.digits, a.places + SPARE_PLACES, out);
}

enum calc_fault calc_apply(enum calc_key op, struct calc_number a, struct calc_number b, struct calc_number *out) {
    switch (op) {
    case CALC_ADD:
        return sum(a, b, 1, out);
    case CALC_SUBTRACT:
        return sum(a, b, -1, out);
    case CALC_MULTIPLY:
        return fit((wide)a.digits * b.digits, a.places + b.places, out);
    case CALC_DIVIDE:
        return quotient(a, b, out);
    default:
        *out = b;
        return CALC_FINE;
    }
}

void calc_number_text(struct calc_number n, char out[CALC_TEXT]) {
    uint64_t size = n.digits < 0 ? 0u - (uint64_t)n.digits : (uint64_t)n.digits, unit = (uint64_t)ten_to(n.places % 19u);
    const char *sign = n.digits < 0 ? "-" : "";
    if (n.places == 0) {
        snprintf(out, CALC_TEXT, "%s%llu", sign, (unsigned long long)size);
    } else {
        snprintf(out, CALC_TEXT, "%s%llu.%0*llu", sign, (unsigned long long)(size / unit), (int)(n.places % 19u),
                 (unsigned long long)(size % unit));
    }
}

/* ── typing ────────────────────────────────────────────────────────────── */

static bool is_digit(char ch) {
    return ch >= '0' && ch <= '9';
}

static uint32_t digits_typed(const char *typed) {
    uint32_t n = 0;
    for (; *typed != '\0'; typed++) {
        n += is_digit(*typed) ? 1u : 0u;
    }
    return n;
}

/* The number a typed text is: "-1.50" is {-15, 1}. */
static struct calc_number typed_value(const char *typed) {
    struct calc_number n = {0, 0};
    bool after_the_point = false;
    for (const char *p = typed; *p != '\0'; p++) {
        if (*p == '.') {
            after_the_point = true;
        } else if (is_digit(*p)) {
            n.digits = n.digits * 10 + (*p - '0');
            n.places += after_the_point ? 1u : 0u;
        }
    }
    n.digits = typed[0] == '-' ? -n.digits : n.digits;
    return trimmed(n);
}

/* The typed text after its sign. */
static char *unsigned_part(char *typed) {
    return typed + (typed[0] == '-' ? 1 : 0);
}

static void append(char *typed, char ch) {
    size_t n = strlen(typed);
    typed[n] = ch, typed[n + 1u] = '\0';
}

/* A digit or the point typed: the first one begins a new number from "0". A
 * lone 0 gives way to the digit, a second point and a digit past the
 * display's room are left out. */
static void type_a_character(struct calc *c, char ch) {
    char *number;
    if (c->typed[0] == '\0') {
        strcpy(c->typed, "0");
    }
    c->operand = true;
    number = unsigned_part(c->typed);
    if (ch == '.') {
        if (strchr(number, '.') == NULL) {
            append(number, ch);
        }
        return;
    }
    if (strcmp(number, "0") == 0) {
        number[0] = '\0';
    }
    if (digits_typed(number) < CALC_DIGITS) {
        append(number, ch);
    }
}

/* The last character typed taken back; with none left the number is 0. A
 * result is not typed, and stays as it is. */
static void take_back(struct calc *c) {
    size_t n = strlen(c->typed);
    if (n == 0) {
        return;
    }
    c->typed[n - 1u] = '\0';
    if (unsigned_part(c->typed)[0] == '\0') {
        strcpy(c->typed, "0");
    }
}

/* The sign changed: of the number being typed (so that typing goes on), or
 * of the result shown. */
static void change_the_sign(struct calc *c) {
    size_t n = strlen(c->typed);
    c->operand = true;
    if (n == 0) {
        c->shown.digits = -c->shown.digits;
    } else if (c->typed[0] == '-') {
        memmove(c->typed, c->typed + 1, n);
    } else {
        memmove(c->typed + 1, c->typed, n + 1u);
        c->typed[0] = '-';
    }
}

/* ── the operations ────────────────────────────────────────────────────── */

static bool is_operator(enum calc_key key) {
    return key == CALC_ADD || key == CALC_SUBTRACT || key == CALC_MULTIPLY || key == CALC_DIVIDE;
}

/* left `op` right becomes what is shown, or the fault. */
static void work_out(struct calc *c, enum calc_key op, struct calc_number left, struct calc_number right) {
    c->fault = calc_apply(op, left, right, &c->shown);
    c->typed[0] = '\0';
}

/* An operator: what waited is worked out first when its right side was
 * given (2 + 3 x shows 5); with none given the new operator takes the old
 * one's place. */
static void press_an_operator(struct calc *c, enum calc_key op) {
    if (c->waiting != CALC_NO_KEY && c->operand) {
        work_out(c, c->waiting, c->held, c->shown);
    }
    c->held = c->shown;
    c->waiting = op;
    c->operand = false;
    c->typed[0] = '\0';
}

/* =: what waits is worked out with what is shown as its right side (2 + =
 * is 4) and remembered; with nothing waiting the remembered operation is
 * done again on what is shown. */
static void press_equals(struct calc *c) {
    if (c->waiting != CALC_NO_KEY) {
        c->last = c->waiting;
        c->again = c->shown;
        c->waiting = CALC_NO_KEY;
        work_out(c, c->last, c->held, c->again);
    } else if (c->last != CALC_NO_KEY) {
        work_out(c, c->last, c->shown, c->again);
    } else {
        c->typed[0] = '\0';
    }
}

/* %: what is shown becomes its hundredth; after + or - that share of the
 * left side (200 + 10 % shows 20, and = then 220). */
static void press_percent(struct calc *c) {
    static const struct calc_number hundred = {100, 0};
    work_out(c, CALC_DIVIDE, c->shown, hundred);
    if (c->fault == CALC_FINE && (c->waiting == CALC_ADD || c->waiting == CALC_SUBTRACT)) {
        work_out(c, CALC_MULTIPLY, c->held, c->shown);
    }
    c->operand = true;
}

/* ── the keys ──────────────────────────────────────────────────────────── */

void calc_init(struct calc *c) {
    memset(c, 0, sizeof *c);
    c->waiting = CALC_NO_KEY, c->last = CALC_NO_KEY;
    strcpy(c->text, "0");
}

/* What a key does when no fault is shown. */
static void press_a_working_key(struct calc *c, enum calc_key key) {
    if (key <= CALC_DIGIT_9) {
        type_a_character(c, (char)('0' + (int)key));
    } else if (key == CALC_POINT) {
        type_a_character(c, '.');
    } else if (is_operator(key)) {
        press_an_operator(c, key);
    } else if (key == CALC_EQUALS) {
        press_equals(c);
    } else if (key == CALC_BACKSPACE) {
        take_back(c);
    } else if (key == CALC_SIGN) {
        change_the_sign(c);
    } else if (key == CALC_PERCENT) {
        press_percent(c);
    }
}

/* The display's text made from the state: the fault, the number as typed
 * (its zeros at the end too), or the number worked out. */
static void write_the_text(struct calc *c) {
    if (c->fault != CALC_FINE) {
        snprintf(c->text, sizeof c->text, "%s", fault_words[c->fault]);
    } else if (c->typed[0] != '\0') {
        snprintf(c->text, sizeof c->text, "%s", c->typed);
    } else {
        calc_number_text(c->shown, c->text);
    }
}

void calc_press(struct calc *c, enum calc_key key) {
    if (key == CALC_CLEAR) {
        calc_init(c);
        return;
    }
    if (c->fault != CALC_FINE || (int)key < 0 || key >= CALC_NO_KEY) {
        return;
    }
    press_a_working_key(c, key);
    if (c->typed[0] != '\0') {
        c->shown = typed_value(c->typed);
    }
    write_the_text(c);
}

const char *calc_text(const struct calc *c) {
    return c->text;
}

/* ── the keyboard ──────────────────────────────────────────────────────── */

struct keysym_key {
    uint32_t keysym;
    enum calc_key key;
};

/* The keysyms that are not digits: the characters, then X11's names. */
static const struct keysym_key keysym_keys[] = {
    {'.', CALC_POINT},       {',', CALC_POINT},
    {'+', CALC_ADD},         {'-', CALC_SUBTRACT},
    {'*', CALC_MULTIPLY},    {'x', CALC_MULTIPLY},
    {'X', CALC_MULTIPLY},    {'/', CALC_DIVIDE},
    {'=', CALC_EQUALS},      {'%', CALC_PERCENT},
    {'c', CALC_CLEAR},       {'C', CALC_CLEAR},
    {0xff08u, CALC_BACKSPACE}, /* BackSpace */
    {0xff0du, CALC_EQUALS},    /* Return */
    {0xff1bu, CALC_CLEAR},     /* Escape */
    {0xffffu, CALC_CLEAR},     /* Delete */
    {0xff8du, CALC_EQUALS},    /* KP_Enter */
    {0xffaau, CALC_MULTIPLY},  /* KP_Multiply */
    {0xffabu, CALC_ADD},       /* KP_Add */
    {0xffacu, CALC_POINT},     /* KP_Separator */
    {0xffadu, CALC_SUBTRACT},  /* KP_Subtract */
    {0xffaeu, CALC_POINT},     /* KP_Decimal */
    {0xffafu, CALC_DIVIDE},    /* KP_Divide */
};

enum calc_key calc_key_of(uint32_t keysym) {
    if (keysym >= '0' && keysym <= '9') {
        return (enum calc_key)(keysym - '0');
    }
    if (keysym >= 0xffb0u && keysym <= 0xffb9u) { /* KP_0 .. KP_9 */
        return (enum calc_key)(keysym - 0xffb0u);
    }
    for (size_t i = 0; i < sizeof keysym_keys / sizeof keysym_keys[0]; i++) {
        if (keysym_keys[i].keysym == keysym) {
            return keysym_keys[i].key;
        }
    }
    return CALC_NO_KEY;
}
