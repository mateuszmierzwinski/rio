/* keys: keys that type a character, in UTF-8, and keys that type none. */
#include "keys.h"

#include <string.h>

#include "check.h"

static void test_keys_that_type(void) {
    char out[5];
    CHECK(keys_text('a', out) == 1 && strcmp(out, "a") == 0);
    CHECK(keys_text('[', out) == 1 && keys_text(':', out) == 1 && keys_text('"', out) == 1 && keys_text(' ', out) == 1);
    CHECK(keys_text(0xe9u, out) == 2 && strcmp(out, "\u00e9") == 0);
    CHECK(keys_text(0x010003b1u, out) == 2 && strcmp(out, "\u03b1") == 0);
    CHECK(keys_text(0x010020acu, out) == 3 && keys_text(0x0101f600u, out) == 4);
}

static void test_keys_that_type_nothing(void) {
    char out[5] = "zz";
    CHECK(keys_text(KEY_ESCAPE, out) == 0 && out[0] == '\0');
    CHECK(keys_text(KEY_RETURN, out) == 0 && keys_text(KEY_UP, out) == 0 && keys_text(KEY_CONTROL_L, out) == 0);
    CHECK(keys_text(0, out) == 0 && keys_text(0x1fu, out) == 0 && keys_text(0x7fu, out) == 0 && keys_text(0x85u, out) == 0);
    CHECK(keys_text(0x0100d800u, out) == 0 && keys_text(0x01110000u, out) == 0 && keys_text(0xffffffffu, out) == 0);
}

static void test_lower_and_lengths(void) {
    CHECK(keys_lower('R') == 'r' && keys_lower('r') == 'r' && keys_lower('.') == '.' && keys_lower(KEY_F5) == KEY_F5);
    CHECK(keys_utf8_length('a') == 1 && keys_utf8_length((char)0xc4) == 2 && keys_utf8_length((char)0xe2) == 3);
    CHECK(keys_utf8_length((char)0xf0) == 4 && keys_utf8_length((char)0x85) == 1); /* a byte that begins nothing: one */
}

int main(void) {
    RUN(test_keys_that_type);
    RUN(test_keys_that_type_nothing);
    RUN(test_lower_and_lengths);
    return check_failures != 0;
}
