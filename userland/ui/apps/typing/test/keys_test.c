/* keys: a key number as its character. */
#include "keys.h"

#include "check.h"

static void test_characters_arrive_as_themselves(void) {
    CHECK(keys_character('a') == 'a' && keys_character('A') == 'A' && keys_character(' ') == ' ');
    CHECK(keys_character('!') == '!' && keys_character('~') == '~' && keys_character('?') == '?');
}

static void test_other_keys_type_nothing(void) {
    CHECK(keys_character(KEY_RETURN) == 0 && keys_character(KEY_ESCAPE) == 0 && keys_character(KEY_BACKSPACE) == 0);
    CHECK(keys_character(0xffe1u) == 0 && keys_character(0x7fu) == 0 && keys_character(0xf3u) == 0);
    CHECK(keys_character(0x01000105u) == 0 && keys_character(0) == 0 && keys_character(0x1fu) == 0);
}

int main(void) {
    RUN(test_characters_arrive_as_themselves);
    RUN(test_other_keys_type_nothing);
    return check_failures != 0;
}
