/* keyset: adding, asking, covering a text, counting. */
#include "keyset.h"

#include "check.h"

static void test_adding_and_asking(void) {
    struct keyset set = {{0, 0}};
    keyset_add(&set, 'f');
    keyset_add_text(&set, "j ~");
    CHECK(keyset_has(&set, 'f') && keyset_has(&set, 'j') && keyset_has(&set, ' ') && keyset_has(&set, '~'));
    CHECK(!keyset_has(&set, 'F') && !keyset_has(&set, 'd') && keyset_count(&set) == 4);
}

static void test_what_is_no_key_stays_out(void) {
    struct keyset set = {{0, 0}};
    keyset_add(&set, '\n');
    keyset_add(&set, (char)0x7f);
    keyset_add(&set, (char)0xc5);
    keyset_add_text(&set, NULL);
    CHECK(keyset_count(&set) == 0 && !keyset_has(&set, '\n') && !keyset_has(&set, (char)0xc5));
    CHECK(!keyset_is_key('\0') && !keyset_is_key('\t') && keyset_is_key(' ') && keyset_is_key('~'));
}

static void test_covering_a_text(void) {
    struct keyset set = {{0, 0}};
    keyset_add_text(&set, "fj ");
    CHECK(keyset_covers(&set, "fj jf") && keyset_covers(&set, ""));
    CHECK(!keyset_covers(&set, "fjd") && !keyset_covers(&set, "f\tj") && !keyset_covers(&set, NULL));
}

int main(void) {
    RUN(test_adding_and_asking);
    RUN(test_what_is_no_key_stays_out);
    RUN(test_covering_a_text);
    return check_failures != 0;
}
