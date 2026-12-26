/* clipboard_test — the clipboard area's put and take: what is put is taken,
 * a long text is cut at a character, an area being written gives nothing,
 * and a length that lies is bounded. */
#include "clipboard.h"

#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) \
    do { \
        if (!(c)) { \
            printf("%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); \
            failures++; \
        } \
    } while (0)

static struct clipboard_area area;
static char big[CLIPBOARD_BYTES * 2u], out[CLIPBOARD_BYTES * 2u];

static void test_what_is_put_is_taken(void) {
    uint32_t seen = 99;
    memset(&area, 0, sizeof area);
    CHECK(clipboard_take(&area, out, sizeof out, &seen) == 0); /* nothing yet */
    clipboard_put(&area, "za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87", 10);
    CHECK(clipboard_take(&area, out, sizeof out, &seen) == 10 && memcmp(out, "za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87", 10) == 0);
    CHECK(seen == 2 && clipboard_changes(&area) == 2);
    clipboard_put(&area, "b", 1);
    CHECK(clipboard_take(&area, out, sizeof out, &seen) == 1 && out[0] == 'b' && seen == 4);
}

static void test_a_short_room_cuts_at_a_character(void) {
    memset(&area, 0, sizeof area);
    clipboard_put(&area, "a\xc5\xbc" "b", 4);
    CHECK(clipboard_take(&area, out, 2, NULL) == 1 && out[0] == 'a'); /* not half of the two-byte letter */
    CHECK(clipboard_take(&area, out, 3, NULL) == 3);
}

static void test_a_long_text_is_cut_at_a_character(void) {
    memset(&area, 0, sizeof area);
    for (uint32_t i = 0; i + 1u < sizeof big; i += 2u) {
        big[i] = '\xc5', big[i + 1u] = '\xbc';
    }
    clipboard_put(&area, big + 1, sizeof big - 2u); /* starts in a letter's second byte: the cut falls mid-letter */
    CHECK(area.length < CLIPBOARD_TEXT_MAX && area.length >= CLIPBOARD_TEXT_MAX - 2u);
    CHECK(((unsigned char)area.text[area.length - 1u] & 0xc0u) == 0x80u); /* ends with a whole letter */
}

static void test_an_area_being_written_gives_nothing(void) {
    memset(&area, 0, sizeof area);
    clipboard_put(&area, "kept", 4);
    atomic_store(&area.changes, 3); /* a writer inside */
    CHECK(clipboard_take(&area, out, sizeof out, NULL) == 0);
    clipboard_put(&area, "new", 3); /* the dead writer's place is taken */
    CHECK((clipboard_changes(&area) & 1u) == 0);
    CHECK(clipboard_take(&area, out, sizeof out, NULL) == 3 && memcmp(out, "new", 3) == 0);
}

static void test_a_length_that_lies_is_bounded(void) {
    memset(&area, 'x', sizeof area);
    atomic_store(&area.changes, 0);
    area.length = 0xffffffffu;
    CHECK(clipboard_take(&area, out, sizeof out, NULL) == CLIPBOARD_TEXT_MAX);
    CHECK(clipboard_take(&area, out, 5, NULL) == 5);
}

int main(void) {
    test_what_is_put_is_taken();
    test_a_short_room_cuts_at_a_character();
    test_a_long_text_is_cut_at_a_character();
    test_an_area_being_written_gives_nothing();
    test_a_length_that_lies_is_bounded();
    printf("clipboard_test: %s\n", failures == 0 ? "ok" : "FAILED");
    return failures == 0 ? 0 : 1;
}
