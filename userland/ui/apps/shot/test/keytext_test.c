/* keytext: keys that type a character, in UTF-8, and keys that type none. */
#include "keytext.h"

#include <string.h>

#include "check.h"

static void test_keys_that_type(void) {
    char out[5];
    CHECK(keytext_of('a', out) == 1 && strcmp(out, "a") == 0);
    CHECK(keytext_of(' ', out) == 1 && strcmp(out, " ") == 0);
    CHECK(keytext_of(0xe9u, out) == 2 && strcmp(out, "\u00e9") == 0);            /* Latin-1 */
    CHECK(keytext_of(0x01000105u, out) == 2 && strcmp(out, "\u0105") == 0);      /* a with ogonek */
    CHECK(keytext_of(0x010020acu, out) == 3 && strcmp(out, "\u20ac") == 0);      /* the euro sign */
    CHECK(keytext_of(0x0101f600u, out) == 4 && strcmp(out, "\U0001f600") == 0);  /* past the first plane */
}

static void test_keys_that_type_nothing(void) {
    char out[5] = "zz";
    CHECK(keytext_of(KEY_ESCAPE, out) == 0 && out[0] == '\0');
    CHECK(keytext_of(KEY_RETURN, out) == 0 && keytext_of(KEY_SHIFT_L, out) == 0 && keytext_of(KEY_BACKSPACE, out) == 0);
    CHECK(keytext_of(0, out) == 0 && keytext_of(0x1fu, out) == 0 && keytext_of(0x7fu, out) == 0 && keytext_of(0x85u, out) == 0);
    CHECK(keytext_of(0x0100d800u, out) == 0 && keytext_of(0x01110000u, out) == 0 && keytext_of(0xffffffffu, out) == 0);
}

static void test_lower(void) {
    CHECK(keytext_lower('Z') == 'z' && keytext_lower('z') == 'z' && keytext_lower('A') == 'a');
    CHECK(keytext_lower('1') == '1' && keytext_lower(KEY_ESCAPE) == KEY_ESCAPE); /* not a letter: as it is */
}

int main(void) {
    RUN(test_keys_that_type);
    RUN(test_keys_that_type_nothing);
    RUN(test_lower);
    return check_failures != 0;
}
