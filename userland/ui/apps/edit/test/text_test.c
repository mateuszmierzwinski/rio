/* utf8, endings, keys: text taken only when it is UTF-8, line ends found and kept, what a key types. */
#include <string.h>

#include "check.h"
#include "endings.h"
#include "keys.h"
#include "utf8.h"

#define VALID(s) utf8_valid(s, sizeof(s) - 1u)

static void test_well_formed_text_is_valid(void) {
    CHECK(VALID(""));
    CHECK(VALID("plain ASCII\n\ttabs"));
    CHECK(VALID("za\xc5\xbc\xc3\xb3\xc5\x82\xc4\x87"));          /* two-byte */
    CHECK(VALID("\xe2\x82\xac \xef\xbf\xbd"));                     /* three-byte: the euro sign, U+FFFD */
    CHECK(VALID("\xf0\x9f\x99\x82 \xf4\x8f\xbf\xbf"));             /* four-byte: an emoji, U+10FFFF */
    CHECK(VALID("a\0b"));                                          /* a NUL is well formed: refused elsewhere */
}

static void test_malformed_text_is_not_valid(void) {
    CHECK(!VALID("\xff"));
    CHECK(!VALID("\x80"));                 /* a tail with no lead */
    CHECK(!VALID("abc\xc5"));              /* cut short */
    CHECK(!VALID("\xe2\x82"));             /* cut short */
    CHECK(!VALID("\xc0\xaf"));             /* overlong '/' */
    CHECK(!VALID("\xe0\x80\xaf"));         /* overlong */
    CHECK(!VALID("\xf0\x80\x80\xaf"));     /* overlong */
    CHECK(!VALID("\xed\xa0\x80"));         /* a surrogate */
    CHECK(!VALID("\xf4\x90\x80\x80"));     /* past U+10FFFF */
    CHECK(!VALID("\xf8\x88\x80\x80\x80")); /* a five-byte form */
    CHECK(!VALID("\xc5z"));                /* a lead with no tail */
    CHECK(!VALID("caf\xe9"));              /* Latin-1 */
}

static void test_nul_is_found(void) {
    CHECK(utf8_has_nul("a\0b", 3));
    CHECK(!utf8_has_nul("abc", 3));
    CHECK(!utf8_has_nul("", 0));
}

static void test_decode_and_encode(void) {
    char out[4];
    uint32_t bytes = 0;
    CHECK(utf8_decode("A", 1, &bytes) == 'A' && bytes == 1);
    CHECK(utf8_decode("\xc5\xbc", 2, &bytes) == 0x17cu && bytes == 2);
    CHECK(utf8_decode("\xf0\x9f\x99\x82", 4, &bytes) == 0x1f642u && bytes == 4);
    CHECK(utf8_decode("\xf0\x9f\x99", 3, &bytes) == UTF8_REPLACEMENT && bytes == 1); /* cut short: one byte taken */
    CHECK(utf8_decode("\x80", 1, &bytes) == UTF8_REPLACEMENT && bytes == 1);
    CHECK(utf8_encode('A', out) == 1 && out[0] == 'A');
    CHECK(utf8_encode(0x17cu, out) == 2 && memcmp(out, "\xc5\xbc", 2) == 0);
    CHECK(utf8_encode(0x20acu, out) == 3 && memcmp(out, "\xe2\x82\xac", 3) == 0);
    CHECK(utf8_encode(0x1f642u, out) == 4 && memcmp(out, "\xf0\x9f\x99\x82", 4) == 0);
    CHECK(utf8_encode(0xd800u, out) == 0);   /* a surrogate is no character */
    CHECK(utf8_encode(0x110000u, out) == 0);
}

static void test_text_is_cut_between_characters(void) {
    const char text[] = "a\xe2\x82\xac"; /* 'a' and the euro sign */
    CHECK(utf8_cut(text, 4) == 4);
    CHECK(utf8_cut(text, 3) == 1);
    CHECK(utf8_cut(text, 2) == 1);
    CHECK(utf8_cut(text, 1) == 1);
    CHECK(utf8_cut(text, 0) == 0);
    CHECK(utf8_is_tail('\x82') && !utf8_is_tail('a') && !utf8_is_tail('\xe2'));
}

static void test_line_ends_are_found(void) {
    CHECK(endings_detect("", 0) == ENDINGS_LF);
    CHECK(endings_detect("one line", 8) == ENDINGS_LF);
    CHECK(endings_detect("a\nb\n", 4) == ENDINGS_LF);
    CHECK(endings_detect("a\r\nb\r\n", 6) == ENDINGS_CRLF);
    CHECK(endings_detect("a\r\nb\nc\n", 7) == ENDINGS_LF);     /* mostly LF */
    CHECK(endings_detect("a\r\nb\r\nc\n", 8) == ENDINGS_CRLF); /* mostly CR LF */
    CHECK(endings_detect("a\rb", 3) == ENDINGS_LF);            /* a CR alone ends no line */
    CHECK(strcmp(endings_name(ENDINGS_CRLF), "CRLF") == 0 && strcmp(endings_name(ENDINGS_LF), "LF") == 0);
}

static void test_line_ends_there_and_back(void) {
    char text[] = "a\r\nb\rc\r\n\r\n", back[32];
    size_t n = endings_to_lf(text, sizeof text - 1u);
    CHECK(n == 7 && memcmp(text, "a\nb\rc\n\n", 7) == 0); /* the lone CR stays */
    CHECK(endings_crlf_size(text, n) == 10);
    CHECK(endings_from_lf(text, n, back) == 10 && memcmp(back, "a\r\nb\rc\r\n\r\n", 10) == 0);
    CHECK(endings_to_lf(text, 0) == 0 && endings_from_lf(text, 0, back) == 0);
}

static void test_keys_type_characters(void) {
    char out[4];
    CHECK(keys_text('a', out) == 1 && out[0] == 'a');
    CHECK(keys_text('~', out) == 1 && out[0] == '~');
    CHECK(keys_text(0xf3u, out) == 2 && memcmp(out, "\xc3\xb3", 2) == 0);        /* Latin-1's o acute */
    CHECK(keys_text(0x0100017cu, out) == 2 && memcmp(out, "\xc5\xbc", 2) == 0);  /* a Unicode keysym */
    CHECK(keys_text(0x010020acu, out) == 3);
}

static void test_other_keys_type_nothing(void) {
    char out[4];
    CHECK(keys_text(KEY_RETURN, out) == 0);
    CHECK(keys_text(KEY_SHIFT_L, out) == 0);
    CHECK(keys_text(KEY_DELETE, out) == 0);
    CHECK(keys_text(0x7fu, out) == 0);
    CHECK(keys_text(0x1bu, out) == 0);
    CHECK(keys_text(0x0100d800u, out) == 0); /* a surrogate */
    CHECK(keys_text(0x01110000u, out) == 0);
    CHECK(keys_lower('C') == 'c' && keys_lower('c') == 'c' && keys_lower(KEY_HOME) == KEY_HOME);
}

int main(void) {
    test_well_formed_text_is_valid();
    test_malformed_text_is_not_valid();
    test_nul_is_found();
    test_decode_and_encode();
    test_text_is_cut_between_characters();
    test_line_ends_are_found();
    test_line_ends_there_and_back();
    test_keys_type_characters();
    test_other_keys_type_nothing();
    return CHECKS_DONE();
}
