/* filekind (src/filekind.h): every kind told from a genuine beginning, what
 * only looks like a kind not taken for it, and what counts as text. */
#include "filekind.h"
#include "filekind_samples.h"

#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); failures++; } } while (0)

/* The kind of bytes written as a string (its closing NUL left out). */
#define KIND(bytes) filekind_of((const uint8_t *)(bytes), sizeof(bytes) - 1)

static void test_every_sample_is_told_for_what_it_is(void) {
    for (size_t i = 0; i < FILEKIND_SAMPLES; i++) {
        const struct filekind_sample *s = &filekind_samples[i];
        enum filekind kind = filekind_of(s->bytes, s->n);
        if (kind != s->kind) {
            fprintf(stderr, "sample %s: told as \"%s\", is \"%s\"\n", s->name, filekind_text(kind), filekind_text(s->kind));
            failures++;
        }
    }
}

static void test_every_kind_has_a_sample_and_words(void) {
    for (int kind = 0; kind < FILEKIND_COUNT; kind++) {
        bool sampled = false;
        for (size_t i = 0; i < FILEKIND_SAMPLES; i++) {
            sampled = sampled || (int)filekind_samples[i].kind == kind;
        }
        if (!sampled || filekind_text((enum filekind)kind) == NULL || filekind_text((enum filekind)kind)[0] == '\0') {
            fprintf(stderr, "kind %d (%s): no sample or no words\n", kind, filekind_text((enum filekind)kind));
            failures++;
        }
    }
}

static void test_words_and_families(void) {
    CHECK(strcmp(filekind_text(FILEKIND_PNG), "PNG picture") == 0 && strcmp(filekind_text(FILEKIND_MP4), "MPEG-4 film") == 0);
    CHECK(strcmp(filekind_text(FILEKIND_TEXT_ASCII), "plain text") == 0);
    CHECK(strcmp(filekind_text(FILEKIND_ELF_RISCV64), "RISC-V 64-bit program") == 0);
    CHECK(filekind_family_of(FILEKIND_WEBP) == FILEKIND_FAMILY_PICTURE && filekind_family_of(FILEKIND_M4A) == FILEKIND_FAMILY_SOUND);
    CHECK(filekind_family_of(FILEKIND_H264) == FILEKIND_FAMILY_FILM && filekind_family_of(FILEKIND_EPUB) == FILEKIND_FAMILY_DOCUMENT);
    CHECK(filekind_family_of(FILEKIND_TAR) == FILEKIND_FAMILY_ARCHIVE && filekind_family_of(FILEKIND_JSON) == FILEKIND_FAMILY_TEXT);
    CHECK(filekind_family_of(FILEKIND_SCRIPT_LUA) == FILEKIND_FAMILY_SCRIPT && filekind_family_of(FILEKIND_ELF_ARM) == FILEKIND_FAMILY_PROGRAM);
    /* a number that is no kind: unknown data, not a read past the table */
    CHECK(strcmp(filekind_text(FILEKIND_COUNT), "unknown data") == 0 && strcmp(filekind_text((enum filekind)-1), "unknown data") == 0);
    CHECK(filekind_family_of(FILEKIND_COUNT) == FILEKIND_FAMILY_OTHER && filekind_family_of((enum filekind)9999) == FILEKIND_FAMILY_OTHER);
}

static void test_nothing_is_an_empty_file(void) {
    CHECK(filekind_of(NULL, 0) == FILEKIND_EMPTY && filekind_of((const uint8_t *)"x", 0) == FILEKIND_EMPTY);
    CHECK(filekind_of(NULL, 16) == FILEKIND_EMPTY); /* no bytes to read, whatever the length claims */
}

static void test_words_that_start_like_a_picture_are_words(void) {
    CHECK(KIND("GIF is a picture format from 1987\n") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("GIF8") == FILEKIND_TEXT_ASCII && KIND("GIF88a") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("BM is how a bitmap file begins\n") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("BM\x46\0\0\0\0\0\0\0\x36\0\0\0\x29\0\0\0") == FILEKIND_UNKNOWN); /* a header length BMP never had */
    CHECK(KIND("RIFF\x24\0\0\0WAVX") == FILEKIND_UNKNOWN && KIND("RIFF and RAFF\n") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("\x89PNG\r\n\x1A") == FILEKIND_UNKNOWN); /* the signature's last byte missing */
    CHECK(KIND("\0\0\1\0\0\0\x10\x10\0\0\1\0\x20\0\x30\0\0\0\x16\0\0\0") == FILEKIND_UNKNOWN); /* an icon file of no icons */
    CHECK(KIND("\0\0\1\0\1\0\x10\x10\0\0\1\0\x20\0\x30\0\0\0\x05\0\0\0") == FILEKIND_UNKNOWN); /* picture inside the directory */
    CHECK(KIND("<svgs are drawings>") == FILEKIND_TEXT_ASCII && KIND("<p>svg</p>") == FILEKIND_TEXT_ASCII);
}

static void test_bytes_that_look_like_sound_are_not_sound(void) {
    static const uint8_t one_frame_then_noise[600] = {[0] = 0xFF, 0xFB, 0x90, 0x00, [200] = 0xFF, 0xFB, [417] = 0x12, 0x34, 0x56, 0x78};
    static const uint8_t one_frame_alone[4] = {0xFF, 0xFB, 0x90, 0x00};
    static const uint8_t layer_one[838] = {[0] = 0xFF, 0xFF, 0x90, 0x00, [417] = 0xFF, 0xFF, 0x90, 0x00};
    static const uint8_t forbidden_rate[8] = {0xFF, 0xFB, 0xF0, 0x00, 0xFF, 0xFB, 0xF0, 0x00};
    CHECK(filekind_of(one_frame_then_noise, sizeof one_frame_then_noise) == FILEKIND_UNKNOWN);
    CHECK(filekind_of(one_frame_alone, sizeof one_frame_alone) == FILEKIND_UNKNOWN);
    CHECK(filekind_of(layer_one, sizeof layer_one) == FILEKIND_UNKNOWN);
    CHECK(filekind_of(forbidden_rate, sizeof forbidden_rate) == FILEKIND_UNKNOWN);
    CHECK(KIND("ID3 tags hold a song's name\n") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("ID3\4\0\0\0\0\0") == FILEKIND_UNKNOWN);          /* a tag header cut one byte short */
    CHECK(KIND("ID3\5\0\0\0\0\0\x0A") == FILEKIND_UNKNOWN);      /* a version ID3 never had */
    CHECK(KIND("ID3\4\0\0\x80\0\0\x0A") == FILEKIND_UNKNOWN);    /* a size byte with its top bit set */
    CHECK(KIND("OggS is the capture pattern\n") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("MThd\0\0\0\7\0\1") == FILEKIND_UNKNOWN && KIND("fLa") == FILEKIND_TEXT_ASCII);
}

static void test_bytes_that_look_like_film_are_not_film(void) {
    static const uint8_t two_syncs_only[564] = {[0] = 0x47, [188] = 0x47, [376] = 0x48};
    static const uint8_t too_short_for_three[300] = {[0] = 0x47, [188] = 0x47};
    static const uint8_t m2ts[580] = {[4] = 0x47, [196] = 0x47, [388] = 0x47};
    CHECK(filekind_of(two_syncs_only, sizeof two_syncs_only) == FILEKIND_UNKNOWN);
    CHECK(filekind_of(too_short_for_three, sizeof too_short_for_three) == FILEKIND_UNKNOWN);
    CHECK(filekind_of(m2ts, sizeof m2ts) == FILEKIND_MPEG_TS);
    CHECK(KIND("The free software song\n") == FILEKIND_TEXT_ASCII && KIND("Do's skip this line\n") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("\0\0\0\4free\0\0\0\0") == FILEKIND_UNKNOWN); /* an atom smaller than its own header */
    CHECK(KIND("\0\0\0\4ftypisom") == FILEKIND_UNKNOWN);     /* a brand box with no room for a brand */
    CHECK(KIND("\0\0\1\xBA\x44\0\4\0") == FILEKIND_UNKNOWN); /* an MPEG program stream's pack, not a NAL */
    CHECK(KIND("\0\0\0\1\x07\x42\0\x1E") == FILEKIND_UNKNOWN); /* parameters that nothing may refer to */
    CHECK(KIND("\0\0\0\1\x29\xF0") == FILEKIND_UNKNOWN);       /* a delimiter marked as reference data */
    CHECK(KIND("\0\0\0\1\x41\x9A") == FILEKIND_UNKNOWN);       /* a slice that is not IDR cannot open a stream */
    CHECK(KIND("\0\0\0\1") == FILEKIND_UNKNOWN && KIND("\0\0\0\0\0\0\0\0\0\0\0\0") == FILEKIND_UNKNOWN);
    CHECK(KIND("\x1A\x45\xDF\xA3\x8B\x42\x86\x81\x01\x42\x82\x84wobm") == FILEKIND_MATROSKA); /* a DocType not known: the container */
    CHECK(KIND("\x1A\x45\xDF\xA3") == FILEKIND_MATROSKA);
}

static void test_archives_and_what_is_packed_as_one(void) {
    CHECK(KIND("PK is short for Phil Katz\n") == FILEKIND_TEXT_ASCII && KIND("PK\3") == FILEKIND_UNKNOWN);
    CHECK(KIND(ZIP_ENTRY("\x18", "\x08") "mimetype" "application/x-something") == FILEKIND_ZIP); /* a type not known: a ZIP */
    CHECK(KIND(ZIP_ENTRY("\0", "\x09") "mimetypes") == FILEKIND_ZIP && KIND(ZIP_ENTRY("\0", "\x14") "META-INF/MANIFEST.MF") == FILEKIND_JAR);
    CHECK(KIND(ZIP_ENTRY("\2", "\5") "a.txt" "hi" ZIP_ENTRY("\0", "\x0B") "_rels/.rels") == FILEKIND_OOXML); /* by its second entry */
    CHECK(KIND("BZh is how bzip2 begins\n") == FILEKIND_TEXT_ASCII && KIND("\x1F\x8B\x07") == FILEKIND_UNKNOWN);
    CHECK(KIND("ustar at the start is not a tar\n") == FILEKIND_TEXT_ASCII);
}

static void test_a_tar_is_a_tar_whatever_its_first_file_is_called(void) {
    static uint8_t tar[512];
    static const char names[][11] = {"GIF89a.txt", "%PDF-notes", "PK\3\4", "ID3\4\0\0\0\0\0\x0A", "#!/bin/sh", "\0\0\0\030ftypis"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        memset(tar, 0, sizeof tar);
        memcpy(tar, names[i], 10);
        memcpy(tar + 257, "ustar  ", 7);
        CHECK(filekind_of(tar, sizeof tar) == FILEKIND_TAR);
    }
    memset(tar, 0, 10);
    CHECK(filekind_of(tar, 261) == FILEKIND_UNKNOWN && filekind_of(tar, 262) == FILEKIND_TAR); /* the mark cut by one byte: no tar */
}

static void test_programs(void) {
    CHECK(KIND("\x7F" "ELF\2\2\1\0" "\0\0\0\0\0\0\0\0" "\0\2" "\0\xF3") == FILEKIND_ELF_RISCV64); /* most significant byte first */
    CHECK(KIND("\x7F" "ELF\2\1\1\0" "\0\0\0\0\0\0\0\0" "\2\0" "\0\xF3") == FILEKIND_ELF_OTHER);   /* 0xF300 is no machine known */
    CHECK(KIND("\x7F" "ELF\2\1\1") == FILEKIND_ELF_OTHER && KIND("\x7F" "ELF") == FILEKIND_ELF_OTHER);
    CHECK(KIND("\x7F" "EL") == FILEKIND_UNKNOWN);
    CHECK(KIND("#!/bin/bash -e\n") == FILEKIND_SCRIPT_SHELL && KIND("#!/usr/bin/env bash\n") == FILEKIND_SCRIPT_SHELL);
    CHECK(KIND("#!/usr/bin/python3.12\n") == FILEKIND_SCRIPT_PYTHON && KIND("#!python") == FILEKIND_SCRIPT_PYTHON);
    CHECK(KIND("#!/usr/bin/pythonic\n") == FILEKIND_SCRIPT_OTHER && KIND("#!/usr/bin/shred\n") == FILEKIND_SCRIPT_OTHER);
    CHECK(KIND("#!") == FILEKIND_SCRIPT_OTHER && KIND("#!\n/bin/sh\n") == FILEKIND_SCRIPT_OTHER && KIND("#!/usr/bin/env") == FILEKIND_SCRIPT_OTHER);
    CHECK(KIND("# not a script\n") == FILEKIND_TEXT_ASCII && KIND("\n#!/bin/sh\n") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("#!/bin/sh\n\0\1\2") == FILEKIND_UNKNOWN); /* a "#!" on binary data is not a script */
}

static void test_what_text_is_written_as(void) {
    CHECK(KIND("\xEF\xBB\xBF\n  <!doctype HTML>\n") == FILEKIND_HTML && KIND("<HTML lang=\"pl\">") == FILEKIND_HTML);
    CHECK(KIND("<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\"/>") == FILEKIND_HTML);
    CHECK(KIND("<?xml version=\"1.0\"?>\n<!DOCTYPE svg PUBLIC \"-//W3C//DTD SVG 1.1//EN\" \"x\">\n<SVG>") == FILEKIND_SVG);
    CHECK(KIND("<?xml version=\"1.0\"?>") == FILEKIND_XML && KIND("<?xml version=\"1.0\"?><svgs/>") == FILEKIND_XML);
    CHECK(KIND("<note>without a declaration</note>") == FILEKIND_TEXT_ASCII && KIND("<") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("[1, 2, 3]\n") == FILEKIND_JSON && KIND(" [ ]") == FILEKIND_JSON && KIND("{}") == FILEKIND_JSON);
    CHECK(KIND("[true]") == FILEKIND_JSON && KIND("[null, 1]") == FILEKIND_JSON && KIND("[{\"a\": 1}]") == FILEKIND_JSON);
    CHECK(KIND("[section]\nkey=value\n") == FILEKIND_TEXT_ASCII && KIND("[test]\n") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("{braces} in prose\n") == FILEKIND_TEXT_ASCII && KIND("{") == FILEKIND_TEXT_ASCII && KIND("[  ") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("{\"imi\xC4\x99\": 1}") == FILEKIND_JSON);
}

static void test_what_counts_as_text(void) {
    static uint8_t full[FILEKIND_PEEK];
    CHECK(KIND("a") == FILEKIND_TEXT_ASCII && KIND("tab\there\r\nand \x1B[1mbold\x1B[0m\n") == FILEKIND_TEXT_ASCII);
    CHECK(KIND("\xC5\xBC") == FILEKIND_TEXT_UTF8 && KIND("\xEF\xBB\xBFhello") == FILEKIND_TEXT_UTF8);
    CHECK(KIND("with a NUL\0inside") == FILEKIND_UNKNOWN && KIND("bell\x07") == FILEKIND_UNKNOWN && KIND("del\x7F") == FILEKIND_UNKNOWN);
    CHECK(KIND("bad \xC3\x28") == FILEKIND_UNKNOWN && KIND("lone \x80") == FILEKIND_UNKNOWN && KIND("never \xFF used") == FILEKIND_UNKNOWN);
    CHECK(KIND("too long \xC0\xAF") == FILEKIND_UNKNOWN && KIND("too long \xE0\x80\xAF") == FILEKIND_UNKNOWN);
    CHECK(KIND("surrogate \xED\xA0\x80") == FILEKIND_UNKNOWN && KIND("past the end \xF4\x90\x80\x80") == FILEKIND_UNKNOWN);
    CHECK(KIND("cut \xE2\x82") == FILEKIND_UNKNOWN); /* a whole short file ending inside a character */
    memset(full, 'a', sizeof full);
    full[sizeof full - 2] = 0xE2, full[sizeof full - 1] = 0x82;
    CHECK(filekind_of(full, sizeof full) == FILEKIND_TEXT_UTF8); /* a full buffer: the file goes on */
    full[sizeof full - 1] = 0x28;
    CHECK(filekind_of(full, sizeof full) == FILEKIND_UNKNOWN);
    CHECK(KIND("\xFE\xFF\0h\0i") == FILEKIND_TEXT_UTF16 && KIND("\xFF\xFE") == FILEKIND_TEXT_UTF16);
    CHECK(KIND("\xFF\xFEh\0\0\0i\0") == FILEKIND_UNKNOWN); /* U+0000 in it: binary that starts like a mark */
}

int main(void) {
    test_every_sample_is_told_for_what_it_is();
    test_every_kind_has_a_sample_and_words();
    test_words_and_families();
    test_nothing_is_an_empty_file();
    test_words_that_start_like_a_picture_are_words();
    test_bytes_that_look_like_sound_are_not_sound();
    test_bytes_that_look_like_film_are_not_film();
    test_archives_and_what_is_packed_as_one();
    test_a_tar_is_a_tar_whatever_its_first_file_is_called();
    test_programs();
    test_what_text_is_written_as();
    test_what_counts_as_text();
    return failures != 0;
}
