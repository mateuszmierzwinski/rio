/* calc: everyday sums without binary noise, left to right, = again, faults and Clear, typing, the keyboard. */
#include "calc.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, #x); \
            failures++; \
        } \
    } while (0)

static struct calc desk;

/* The key a character of a test's line stands for: the keyboard's own, and
 * two the keyboard has none for (< BackSpace, ~ sign change). */
static enum calc_key key_in_a_line(char ch) {
    if (ch == '<') {
        return CALC_BACKSPACE;
    }
    return ch == '~' ? CALC_SIGN : calc_key_of((uint32_t)(unsigned char)ch);
}

/* Whether a fresh calculator shows `text` after these keys. */
static bool shows(const char *keys, const char *text) {
    calc_init(&desk);
    for (; *keys != '\0'; keys++) {
        calc_press(&desk, key_in_a_line(*keys));
    }
    if (strcmp(calc_text(&desk), text) != 0) {
        fprintf(stderr, "  shows \"%s\", not \"%s\"\n", calc_text(&desk), text);
        return false;
    }
    return true;
}

static void test_everyday_sums(void) {
    CHECK(shows("", "0"));
    CHECK(shows("0.1+0.2=", "0.3"));
    CHECK(shows("0.1*3=", "0.3"));
    CHECK(shows("1.1*1.1=", "1.21"));
    CHECK(shows("3-5=", "-2"));
    CHECK(shows("0.5-1=", "-0.5"));
    CHECK(shows("10/4=", "2.5"));
    CHECK(shows("19.99+0.01=", "20"));
    CHECK(shows("123456*654321=", "80779853376"));
}

static void test_left_to_right_and_again(void) {
    CHECK(shows("2+3*4=", "20")); /* a desk calculator: no precedence */
    CHECK(shows("2+3*", "5"));    /* the sum shows when the next operator is pressed */
    CHECK(shows("2+3==", "8"));
    CHECK(shows("2*3===", "54"));
    CHECK(shows("2+3=*4=", "20")); /* a result is the next left side */
    CHECK(shows("2+3=4", "4"));    /* a digit after = begins a new number */
    CHECK(shows("2+3=4=", "7"));   /* and = does the last operation on it */
    CHECK(shows("2+*3=", "6"));    /* an operator after another takes its place */
    CHECK(shows("2+=", "4"));      /* no right side: what is shown */
    CHECK(shows("7=", "7"));       /* nothing to do */
}

static void test_rounding_to_the_display(void) {
    struct calc_number n = {0, 0};
    CHECK(shows("1/3=", "0.33333333333"));
    CHECK(shows("2/3=", "0.66666666667"));
    CHECK(shows("2~/3=", "-0.66666666667")); /* half away from zero */
    CHECK(shows("100000/3=", "33333.3333333"));
    CHECK(shows("1/999999999999=", "0")); /* too small for the display: nothing of it is left */
    CHECK(calc_apply(CALC_ADD, (struct calc_number){99999999999, 0}, (struct calc_number){5, 2}, &n) == CALC_FINE);
    CHECK(n.digits == 999999999991 && n.places == 1); /* 99999999999.05 has one place of room */
    CHECK(calc_apply(CALC_SUBTRACT, (struct calc_number){15, 1}, (struct calc_number){5, 1}, &n) == CALC_FINE);
    CHECK(n.digits == 1 && n.places == 0); /* 1.0 is 1 */
    CHECK(calc_apply(CALC_EQUALS, (struct calc_number){1, 0}, (struct calc_number){7, 0}, &n) == CALC_FINE && n.digits == 7);
}

static void test_faults_and_clear(void) {
    struct calc_number n = {42, 0};
    CHECK(shows("1/0=", "Cannot divide by zero"));
    CHECK(shows("1/0=5+2=", "Cannot divide by zero")); /* nothing but Clear is taken */
    CHECK(shows("1/0=<~%", "Cannot divide by zero"));
    CHECK(shows("1/0=c", "0"));
    CHECK(shows("1/0=c2+3=", "5")); /* and nothing of before is left */
    CHECK(shows("5/0+", "Cannot divide by zero")); /* found when the next operator works it out */
    CHECK(shows("0/0=", "Cannot divide by zero"));
    CHECK(shows("999999999999*10=", "Too large"));
    CHECK(shows("999999999999+1=", "Too large"));
    CHECK(shows("999999999999~-1=", "Too large"));
    CHECK(shows("999999999999*10=c7", "7"));
    CHECK(shows("999999999999+0=", "999999999999")); /* the largest that fits */
    CHECK(calc_apply(CALC_DIVIDE, (struct calc_number){1, 0}, (struct calc_number){0, 0}, &n) == CALC_DIVIDED_BY_ZERO);
    CHECK(n.digits == 42); /* a fault leaves the result alone */
    CHECK(calc_apply(CALC_ADD, (struct calc_number){999999999999, 0}, (struct calc_number){5, 1}, &n) == CALC_TOO_LARGE); /* rounds up past the display */
}

static void test_typing(void) {
    CHECK(shows("007", "7"));
    CHECK(shows("1.50", "1.50")); /* as typed */
    CHECK(shows("1.50+", "1.5")); /* as a number */
    CHECK(shows(".5", "0.5"));
    CHECK(shows("1..2", "1.2"));
    CHECK(shows("1234567890123", "123456789012")); /* the display's digits and no more */
    CHECK(shows("0.123456789012", "0.12345678901"));
    CHECK(shows("123<", "12"));
    CHECK(shows("1.5<<", "1"));
    CHECK(shows("1<", "0"));
    CHECK(shows("1<<<", "0"));
    CHECK(shows("5~<", "0"));     /* the sign goes with the last digit */
    CHECK(shows("2+3=<", "5"));   /* a result is not typed */
    CHECK(shows("12<<5+1=", "6"));
}

static void test_sign_and_percent(void) {
    CHECK(shows("5~", "-5"));
    CHECK(shows("5~~", "5"));
    CHECK(shows("~5", "5")); /* the sign is of a number that is there: before one, it is 0's */
    CHECK(shows("5~2", "-52"));
    CHECK(shows("2+3=~", "-5"));
    CHECK(shows("0=~", "0")); /* never -0 */
    CHECK(shows("8*2~=", "-16"));
    CHECK(shows("50%", "0.5"));
    CHECK(shows("200+10%", "20"));
    CHECK(shows("200+10%=", "220"));
    CHECK(shows("200-10%=", "180"));
    CHECK(shows("200*10%=", "20"));
}

static void test_the_keyboard(void) {
    CHECK(calc_key_of('0') == CALC_DIGIT_0 && calc_key_of('9') == CALC_DIGIT_9);
    CHECK(calc_key_of(0xffb7u) == (enum calc_key)7); /* KP_7 */
    CHECK(calc_key_of(0xff0du) == CALC_EQUALS && calc_key_of(0xff8du) == CALC_EQUALS);
    CHECK(calc_key_of(0xff1bu) == CALC_CLEAR && calc_key_of(0xff08u) == CALC_BACKSPACE);
    CHECK(calc_key_of(',') == CALC_POINT && calc_key_of('x') == CALC_MULTIPLY && calc_key_of(0xffafu) == CALC_DIVIDE);
    CHECK(calc_key_of('a') == CALC_NO_KEY && calc_key_of(0) == CALC_NO_KEY && calc_key_of(0xffe3u) == CALC_NO_KEY);
    CHECK(shows("12", "12"));
    calc_press(&desk, CALC_NO_KEY); /* a key that is none changes nothing */
    calc_press(&desk, (enum calc_key)99);
    calc_press(&desk, (enum calc_key)-1);
    CHECK(strcmp(calc_text(&desk), "12") == 0);
}

static void test_a_number_as_text(void) {
    char text[CALC_TEXT];
    calc_number_text((struct calc_number){-5, 1}, text);
    CHECK(strcmp(text, "-0.5") == 0);
    calc_number_text((struct calc_number){0, 0}, text);
    CHECK(strcmp(text, "0") == 0);
    calc_number_text((struct calc_number){1, 11}, text);
    CHECK(strcmp(text, "0.00000000001") == 0);
    calc_number_text((struct calc_number){-999999999999, 0}, text);
    CHECK(strcmp(text, "-999999999999") == 0);
}

int main(void) {
    test_everyday_sums();
    test_left_to_right_and_again();
    test_rounding_to_the_display();
    test_faults_and_clear();
    test_typing();
    test_sign_and_percent();
    test_the_keyboard();
    test_a_number_as_text();
    return failures == 0 ? 0 : 1;
}
