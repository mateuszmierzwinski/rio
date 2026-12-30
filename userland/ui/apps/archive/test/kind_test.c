#include <string.h>

#include "check.h"
#include "kind.h"

static enum archive_kind of(const char *bytes, size_t n) {
    return kind_of_bytes((const uint8_t *)bytes, n);
}

static void test_the_marks(void) {
    uint8_t tar[KIND_HEAD] = {0};
    memcpy(tar, "name.txt", 8);
    memcpy(tar + 257, "ustar", 5);
    CHECK(of("PK\x03\x04rest", 8) == KIND_ZIP);
    CHECK(of("PK\x05\x06", 4) == KIND_ZIP);
    CHECK(of("7z\xbc\xaf\x27\x1c\x00\x04", 8) == KIND_7Z);
    CHECK(of("\x1f\x8b\x08", 3) == KIND_GZIP);
    CHECK(of("BZh91AY", 7) == KIND_BZIP2);
    CHECK(of("\xfd" "7zXZ\x00\x00", 7) == KIND_XZ);
    CHECK(kind_of_bytes(tar, sizeof tar) == KIND_TAR);
}

static void test_lzma_alone(void) {
    const uint8_t usual[13] = {0x5d, 0, 0, 0x80, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
    const uint8_t sized[13] = {0x5d, 0, 0, 0x10, 0, 0x00, 0x10, 0, 0, 0, 0, 0, 0};
    uint8_t bad[13];
    CHECK(kind_of_bytes(usual, 13) == KIND_LZMA);
    CHECK(kind_of_bytes(sized, 13) == KIND_LZMA);
    memcpy(bad, usual, 13);
    bad[0] = 0xe1; /* past the largest properties byte */
    CHECK(kind_of_bytes(bad, 13) == KIND_UNKNOWN);
    memcpy(bad, usual, 13);
    bad[2] = 0x33; /* a dictionary size no encoder writes */
    CHECK(kind_of_bytes(bad, 13) == KIND_UNKNOWN);
    memcpy(bad, sized, 13);
    bad[12] = 0x7f; /* an unpacked size beyond belief */
    CHECK(kind_of_bytes(bad, 13) == KIND_UNKNOWN);
    CHECK(kind_of_bytes(usual, 12) == KIND_UNKNOWN);
}

static void test_what_is_no_archive(void) {
    uint8_t zeros[KIND_HEAD] = {0};
    CHECK(of("hello, world\n", 13) == KIND_UNKNOWN);
    CHECK(of("", 0) == KIND_UNKNOWN);
    CHECK(kind_of_bytes(NULL, 0) == KIND_UNKNOWN);
    CHECK(kind_of_bytes(zeros, sizeof zeros) == KIND_UNKNOWN);
    CHECK(of("PK", 2) == KIND_UNKNOWN);
    CHECK(of("\x1f", 1) == KIND_UNKNOWN);
}

static void test_a_tar_cut_short(void) {
    uint8_t tar[KIND_HEAD] = {0};
    memcpy(tar + 257, "ustar", 5);
    CHECK(kind_of_bytes(tar, 262) == KIND_TAR);
    CHECK(kind_of_bytes(tar, 261) == KIND_UNKNOWN);
    CHECK(kind_of_bytes(tar, 257) == KIND_UNKNOWN);
}

static void test_labels_and_packers(void) {
    CHECK(strcmp(kind_label(KIND_ZIP, false), "Zip") == 0);
    CHECK(strcmp(kind_label(KIND_GZIP, false), "tar.gz") == 0);
    CHECK(strcmp(kind_label(KIND_GZIP, true), "gzip-packed file") == 0);
    CHECK(strcmp(kind_label(KIND_ZIP, true), "Zip") == 0);
    CHECK(strcmp(kind_label((enum archive_kind)99, false), "Unknown") == 0);
    CHECK(kind_is_packer(KIND_XZ) && kind_is_packer(KIND_LZMA) && !kind_is_packer(KIND_ZIP) && !kind_is_packer(KIND_TAR));
}

static void test_the_words_of_kinds(void) {
    CHECK(strcmp(kind_suffix_of_word("zip"), ".zip") == 0);
    CHECK(strcmp(kind_suffix_of_word("tar.lzma"), ".tar.lzma") == 0);
    CHECK(strcmp(kind_suffix_of_word("7z"), ".7z") == 0);
    CHECK(kind_suffix_of_word("rar") == NULL);
    CHECK(kind_suffix_of_word(".zip") == NULL);
    CHECK(kind_suffix_of_word("") == NULL);
    CHECK(kind_suffix_of_word(NULL) == NULL);
    CHECK(kind_suffix_of_word("ZIP") == NULL);
}

static void test_suffixes(void) {
    CHECK(kind_suffix_length("photos.tar.gz") == 7);
    CHECK(kind_suffix_length("a.zip") == 4);
    CHECK(kind_suffix_length("A.ZIP") == 4);
    CHECK(kind_suffix_length("x.tgz") == 4);
    CHECK(kind_suffix_length("notes.txt.gz") == 3);
    CHECK(kind_suffix_length("notes.txt") == 0);
    CHECK(kind_suffix_length(".zip") == 0);
    CHECK(kind_suffix_length("") == 0);
    CHECK(kind_suffix_length(NULL) == 0);
    CHECK(kind_packer_suffix_length("notes.txt.gz") == 3);
    CHECK(kind_packer_suffix_length("x.tar.lzma") == 5);
    CHECK(kind_packer_suffix_length("a.zip") == 0);
    CHECK(kind_packer_suffix_length(".gz") == 0);
}

int main(void) {
    RUN(test_the_marks);
    RUN(test_lzma_alone);
    RUN(test_what_is_no_archive);
    RUN(test_a_tar_cut_short);
    RUN(test_labels_and_packers);
    RUN(test_the_words_of_kinds);
    RUN(test_suffixes);
    return check_failures != 0;
}
