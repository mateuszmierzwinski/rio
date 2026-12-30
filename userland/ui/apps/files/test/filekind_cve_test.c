/* filekind against a hostile disk (CLAUDE.md Rule 25). The class is the one
 * every parser of file headers has had: a length, an offset or a count taken
 * from the file and followed out of the buffer (libmagic's CDF and ELF note
 * readers, CVE-2014-0207, CVE-2014-3478, CVE-2014-3710, CVE-2019-18218;
 * unzip and libarchive on entry name lengths; MP4 box sizes of 0 and 1 in
 * every demuxer; EBML lengths in libebml, CVE-2015-8789), or followed for
 * ever (CVE-2014-8117).
 *
 * Every buffer is tried twice between two pages that cannot be read: once
 * ending exactly at the page above, once starting exactly after the page
 * below. A read one byte outside it kills the test, with or without
 * AddressSanitizer; under it the same holds for the heap copy. */
#include "filekind.h"
#include "filekind_samples.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

static int failures;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "%s:%d: CHECK(%s)\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define EDGE_ROOM (64u * 1024u) /* the longest buffer tried */

static uint8_t *edge_low, *edge_high; /* the first byte that can be read, and the first after the last */

/* EDGE_ROOM bytes (a whole number of pages) with a page that cannot be
 * touched on either side. */
static void edge_open(void) {
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    uint8_t *all = mmap(NULL, EDGE_ROOM + 2 * page, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (all == MAP_FAILED || EDGE_ROOM % page != 0 || mprotect(all + page, EDGE_ROOM, PROT_READ | PROT_WRITE) != 0) {
        perror("edge_open");
        exit(2);
    }
    edge_low = all + page;
    edge_high = edge_low + EDGE_ROOM;
}

/* The kind told of a copy of the bytes placed at `where`. */
static enum filekind kind_of_copy_at(uint8_t *where, const uint8_t *bytes, size_t n) {
    if (n != 0) {
        memcpy(where, bytes, n);
    }
    return filekind_of(where, n);
}

/* The kind of these bytes, told against both edges and from a heap block of
 * exactly their length; all three must agree and be a kind. */
static enum filekind kind_at_the_edge(const uint8_t *bytes, size_t n) {
    uint8_t *heap = malloc(n != 0 ? n : 1);
    enum filekind high = kind_of_copy_at(edge_high - n, bytes, n), low = kind_of_copy_at(edge_low, bytes, n);
    enum filekind on_heap = heap != NULL ? kind_of_copy_at(heap, bytes, n) : high;
    free(heap);
    if (high != low || high != on_heap || (unsigned)high >= FILEKIND_COUNT) {
        fprintf(stderr, "a buffer of %zu bytes: kinds %d, %d, %d\n", n, (int)high, (int)low, (int)on_heap);
        failures++;
    }
    return high;
}

/* The kind, at the edge, of bytes written as a string (its NUL left out). */
#define EDGE(bytes) kind_at_the_edge((const uint8_t *)(bytes), sizeof(bytes) - 1)

/* xorshift32: the same "random" bytes on every run, so a failure repeats. */
static uint32_t random_state = 0x52494F21u;
static uint32_t random_next(void) {
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static void random_fill(uint8_t *out, size_t n) {
    for (size_t i = 0; i < n; i++) {
        out[i] = (uint8_t)(random_next() >> 11);
    }
}

static void test_buffers_too_short_for_any_signature(void) {
    uint8_t few[3] = {0, 0, 0};
    CHECK(kind_at_the_edge(few, 0) == FILEKIND_EMPTY);
    for (uint32_t first = 0; first < 256; first++) {
        for (uint32_t next = 0; next < 256; next++) {
            few[0] = (uint8_t)first, few[1] = (uint8_t)next, few[2] = (uint8_t)(first ^ next);
            for (size_t n = 1; n <= sizeof few; n++) {
                (void)kind_at_the_edge(few, n);
            }
        }
    }
}

static void test_every_sample_cut_at_every_length(void) {
    for (size_t i = 0; i < FILEKIND_SAMPLES; i++) {
        const struct filekind_sample *s = &filekind_samples[i];
        for (size_t n = 0; n <= s->n; n++) {
            (void)kind_at_the_edge(s->bytes, n);
        }
        CHECK(kind_at_the_edge(s->bytes, s->n) == s->kind);
    }
}

static void test_every_sample_with_each_byte_spoiled(void) {
    static uint8_t spoiled[1024];
    static const uint8_t worst[] = {0x00, 0x01, 0x7F, 0x80, 0xFF};
    for (size_t i = 0; i < FILEKIND_SAMPLES; i++) {
        const struct filekind_sample *s = &filekind_samples[i];
        for (size_t at = 0; at < s->n && at < 64; at++) {
            for (size_t w = 0; w < sizeof worst; w++) {
                memcpy(spoiled, s->bytes, s->n);
                spoiled[at] = worst[w];
                (void)kind_at_the_edge(spoiled, s->n);
            }
        }
    }
}

static void test_a_zip_whose_lengths_point_past_the_end(void) {
    CHECK(EDGE("PK\3\4\x14\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\xFF\xFF\xFF\xFF") == FILEKIND_ZIP); /* name and extra of 65535 */
    CHECK(EDGE("PK\3\4\x14\0\0\0\0\0\0\0\0\0\0\0\0\0\xFF\xFF\xFF\xFF\0\0\0\0\0\0\0\0") == FILEKIND_ZIP); /* 4 GiB packed */
    CHECK(EDGE("PK\3\4\x14\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\x08\0\xFF\xFF" "mimetype") == FILEKIND_ZIP); /* its data past the end */
    CHECK(EDGE("PK\3\4\x14\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\x14\0\0\0META-INF/MANIFEST.M") == FILEKIND_ZIP); /* the name cut by one */
    CHECK(EDGE("PK\3\4\x14\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\x08\0\0\0" "mimetype" "application/epub+zi") == FILEKIND_ZIP);
    CHECK(EDGE(ZIP_ENTRY("\0", "\1") "a" "PK\3\4") == FILEKIND_ZIP); /* a second entry that is only its signature */
    CHECK(EDGE(ZIP_ENTRY("\0", "\1") "a") == FILEKIND_ZIP);          /* the next entry would start exactly at the end */
    CHECK(EDGE("PK\3\4\x14\0\x08\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\1\0\0\0" "a" ZIP_ENTRY("\0", "\x0B") "_rels/.rels") == FILEKIND_ZIP);
    CHECK(EDGE("PK\3\4\x14\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\x08\0\0") == FILEKIND_ZIP); /* 29 bytes: no whole header */
}

static void test_a_zip_of_more_entries_than_are_read(void) {
    static uint8_t many[EDGE_ROOM];
    static const char entry[] = ZIP_ENTRY("\0", "\1") "a";
    static const char last[] = ZIP_ENTRY("\0", "\x14") "META-INF/MANIFEST.MF";
    size_t at = 0;
    while (at + 2 * sizeof entry + sizeof last < sizeof many) {
        memcpy(many + at, entry, sizeof entry - 1);
        at += sizeof entry - 1;
    }
    memcpy(many + at, last, sizeof last - 1);
    CHECK(kind_at_the_edge(many, at + sizeof last - 1) == FILEKIND_ZIP); /* the telling name is far past the entries read */
}

static void test_an_mp4_box_of_impossible_size(void) {
    CHECK(EDGE("\0\0\0\0" "ftypM4A \0\0\0\0M4A ") == FILEKIND_M4A);                 /* 0: to the file's end */
    CHECK(EDGE("\0\0\0\0" "ftyp") == FILEKIND_MP4 && EDGE("\0\0\0\0" "ftypM4A") == FILEKIND_MP4);
    CHECK(EDGE("\0\0\0\1" "ftyp\0\0\0\0\0\0\0\x20" "qt  \0\0\0\0qt  ") == FILEKIND_MOV); /* 1: the size is the 64-bit one */
    CHECK(EDGE("\0\0\0\1" "ftyp") == FILEKIND_MP4 && EDGE("\0\0\0\1" "ftyp\0\0\0") == FILEKIND_MP4);
    CHECK(EDGE("\0\0\0\1" "ftyp\xFF\xFF\xFF\xFF\xFF\xFF\xFF\xFF" "M4A ") == FILEKIND_M4A); /* 16 EiB */
    CHECK(EDGE("\0\0\0\1" "ftyp\0\0\0\0\0\0\0\0" "M4A ") == FILEKIND_M4A);
    CHECK(EDGE("\0\0\0\1" "ftyp\0\0\0\0\0\0\0\1" "M4A ") == FILEKIND_MP4);          /* a box of one byte holds no brand */
    CHECK(EDGE("\xFF\xFF\xFF\xFF" "ftypisom\0\0\0\0isomM4A ") == FILEKIND_M4A);      /* 4 GiB: held to the buffer */
    CHECK(EDGE("\0\0\0\x10" "ftypisom\0\0\0\0M4A ") == FILEKIND_MP4);                /* a brand outside the box is not the box's */
    CHECK(EDGE("\0\0\0\x18" "ftypisom\0\0\0\0isomM4") == FILEKIND_MP4);              /* the last brand cut */
    CHECK(EDGE("\0\0\0\2" "ftypisom") == FILEKIND_UNKNOWN && EDGE("\0\0\0\x0B" "ftypisom") == FILEKIND_UNKNOWN);
    CHECK(EDGE("\0\0\0\1" "mdat") == FILEKIND_MOV && EDGE("\xFF\xFF\xFF\xFF" "moov") == FILEKIND_MOV && EDGE("\0\0\0\1" "mda") == FILEKIND_UNKNOWN);
}

static void test_an_ebml_length_that_runs_off_the_end(void) {
    CHECK(EDGE("\x1A\x45\xDF\xA3\x01\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x42\x82\x84webm") == FILEKIND_WEBM); /* a header of unknown length */
    CHECK(EDGE("\x1A\x45\xDF\xA3\x01\xFF\xFF\xFF\xFF\xFF\xFF") == FILEKIND_MATROSKA);                 /* that length itself cut */
    CHECK(EDGE("\x1A\x45\xDF\xA3\x00\x42\x82\x84webm") == FILEKIND_MATROSKA);                         /* a length of no length */
    CHECK(EDGE("\x1A\x45\xDF\xA3\x8B\x42\x86\x01\xFF\xFF\xFF\xFF\xFF\xFF\xFF\x42\x82\x84webm") == FILEKIND_MATROSKA); /* an element of 2^56 */
    CHECK(EDGE("\x1A\x45\xDF\xA3\x9F\x42\x82\x01\xFF\xFF\xFF\xFF\xFF\xFF\xFFwebm") == FILEKIND_MATROSKA); /* a DocType of 2^56 bytes */
    CHECK(EDGE("\x1A\x45\xDF\xA3\x9F\x42\x82\x88matrosk") == FILEKIND_MATROSKA);                      /* the name cut by one */
    CHECK(EDGE("\x1A\x45\xDF\xA3\x9F\x42\x82\x84web") == FILEKIND_MATROSKA);
    CHECK(EDGE("\x1A\x45\xDF\xA3\x83\x42\x82\x84webm") == FILEKIND_MATROSKA); /* the DocType's size past the header's 3 bytes */
    CHECK(EDGE("\x1A\x45\xDF\xA3\x9F\x42") == FILEKIND_MATROSKA && EDGE("\x1A\x45\xDF\xA3\x9F\x42\x82") == FILEKIND_MATROSKA);
    CHECK(EDGE("\x1A\x45\xDF\xA3\x9F\x00\x00\x00\x00") == FILEKIND_MATROSKA); /* names that are no numbers */
}

static void test_an_ebml_header_of_many_small_elements(void) {
    static uint8_t many[EDGE_ROOM];
    memcpy(many, "\x1A\x45\xDF\xA3\x01\xFF\xFF\xFF\xFF\xFF\xFF\xFF", 12);
    for (size_t at = 12; at + 1 < sizeof many; at += 2) {
        many[at] = 0xEC, many[at + 1] = 0x80; /* a Void element of no bytes */
    }
    memcpy(many + sizeof many - 8, "\x42\x82\x84webm", 7);
    CHECK(kind_at_the_edge(many, sizeof many) == FILEKIND_WEBM); /* walked to its end, once, and inside it */
}

static void test_counts_and_lengths_in_other_headers(void) {
    static const uint8_t frame_then_three_bytes[420] = {[0] = 0xFF, 0xFB, 0x90, 0x00, [417] = 0xFF, 0xFB, 0x90};
    static const uint8_t longest_frame[1445] = {[0] = 0xFF, 0xFB, 0xEA, 0x00, [1441] = 0xFF, 0xFB, 0xEA, 0x00}; /* 320 kbit/s at 32 kHz, padded */
    static const uint8_t syncs_to_the_last_byte[377] = {[0] = 0x47, [188] = 0x47, [376] = 0x47};
    CHECK(kind_at_the_edge(frame_then_three_bytes, sizeof frame_then_three_bytes) == FILEKIND_UNKNOWN);
    CHECK(kind_at_the_edge(longest_frame, sizeof longest_frame) == FILEKIND_MP3);
    CHECK(kind_at_the_edge(syncs_to_the_last_byte, sizeof syncs_to_the_last_byte) == FILEKIND_MPEG_TS);
    CHECK(EDGE("OggS\0\2\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\xFF") == FILEKIND_OGG); /* 255 segments, none there */
    CHECK(EDGE("OggS\0\2\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\1\x1E\x01vorbi") == FILEKIND_OGG);
    CHECK(EDGE("OggS") == FILEKIND_OGG && EDGE("OggS\1") == FILEKIND_UNKNOWN);
    CHECK(EDGE("\0\0\1\0\xFF\xFF\x10\x10\0\0\1\0\x20\0\x30\0\0\0\x16\0\0\0") == FILEKIND_UNKNOWN); /* 65535 icons before byte 22 */
    CHECK(EDGE("\0\0\1\0\1\0\x10\x10\0\0\1\0\x20\0\x30\0\0\0\x16\0\0") == FILEKIND_UNKNOWN);       /* the entry cut by one */
    CHECK(EDGE("BM\x46\0\0\0\0\0\0\0\x36\0\0\0\x28\0\0") == FILEKIND_UNKNOWN);
    CHECK(EDGE("\x7F" "ELF\2\1\1\0\0\0\0\0\0\0\0\0\2\0\xF3") == FILEKIND_ELF_OTHER); /* the machine's second byte missing */
    CHECK(EDGE("\0\0") == FILEKIND_UNKNOWN && EDGE("\0\0\1") == FILEKIND_UNKNOWN && EDGE("\0\0\0\0\0\0\0\0\1") == FILEKIND_UNKNOWN);
    CHECK(EDGE("ID3\4\0\0\0\0\0") == FILEKIND_UNKNOWN && EDGE("RIFF\x24\0\0\0WAV") == FILEKIND_UNKNOWN);
}

static void test_text_that_ends_where_a_reader_looks_next(void) {
    CHECK(EDGE("#!") == FILEKIND_SCRIPT_OTHER && EDGE("#! ") == FILEKIND_SCRIPT_OTHER && EDGE("#!/") == FILEKIND_SCRIPT_OTHER);
    CHECK(EDGE("#!/usr/bin/env -S -i -") == FILEKIND_SCRIPT_OTHER && EDGE("#!env") == FILEKIND_SCRIPT_OTHER);
    CHECK(EDGE("#!/bin/sh") == FILEKIND_SCRIPT_SHELL && EDGE("#!/usr/bin/env  \t sh") == FILEKIND_SCRIPT_SHELL);
    CHECK(EDGE("<") == FILEKIND_TEXT_ASCII && EDGE("<?xml") == FILEKIND_XML && EDGE("<?xml ?><") == FILEKIND_XML);
    CHECK(EDGE("<svg") == FILEKIND_SVG && EDGE("<?xml ?><sv") == FILEKIND_XML && EDGE("<!doctype htm") == FILEKIND_TEXT_ASCII);
    CHECK(EDGE("[") == FILEKIND_TEXT_ASCII && EDGE("[ \n\t ") == FILEKIND_TEXT_ASCII && EDGE("[tru") == FILEKIND_TEXT_ASCII);
    CHECK(EDGE("\xEF\xBB\xBF") == FILEKIND_TEXT_UTF8 && EDGE("\xEF\xBB") == FILEKIND_UNKNOWN && EDGE("\xEF\xBB\xBF \n") == FILEKIND_TEXT_UTF8);
    CHECK(EDGE("a\xF0") == FILEKIND_UNKNOWN && EDGE("a\xF0\x9F\x99") == FILEKIND_UNKNOWN && EDGE("\xFF\xFEh") == FILEKIND_TEXT_UTF16);
}

static void test_a_long_first_line_and_a_full_buffer_cut_in_a_character(void) {
    static uint8_t line[EDGE_ROOM];
    memset(line, '/', sizeof line);
    memcpy(line, "#!", 2);
    CHECK(kind_at_the_edge(line, sizeof line) == FILEKIND_SCRIPT_OTHER); /* one word of 64 KiB, and no end of line */
    memset(line, 'a', sizeof line);
    for (size_t cut = 1; cut <= 3; cut++) {
        memcpy(line + FILEKIND_PEEK - cut, "\xF0\x9F\x99", cut);
        CHECK(kind_at_the_edge(line, FILEKIND_PEEK) == FILEKIND_TEXT_UTF8);
        memset(line + FILEKIND_PEEK - cut, 'a', cut);
    }
}

#define RANDOM_BUFFERS 4000u

static void test_random_bytes(void) {
    static uint8_t noise[1024];
    for (uint32_t i = 0; i < RANDOM_BUFFERS; i++) {
        size_t n = random_next() % (sizeof noise + 1);
        random_fill(noise, n);
        (void)kind_at_the_edge(noise, n);
    }
}

/* Random bytes behind a genuine beginning, so the readers of each format
 * are reached and fed lengths nobody chose. */
static void test_random_bytes_after_every_signature(void) {
    static uint8_t noise[1024];
    for (uint32_t i = 0; i < RANDOM_BUFFERS; i++) {
        const struct filekind_sample *s = &filekind_samples[random_next() % FILEKIND_SAMPLES];
        size_t n = random_next() % (sizeof noise + 1), kept = random_next() % 33;
        random_fill(noise, n);
        memcpy(noise, s->bytes, kept < s->n && kept < n ? kept : (s->n < n ? s->n : n));
        (void)kind_at_the_edge(noise, n);
    }
}

int main(void) {
    edge_open();
    test_buffers_too_short_for_any_signature();
    test_every_sample_cut_at_every_length();
    test_every_sample_with_each_byte_spoiled();
    test_a_zip_whose_lengths_point_past_the_end();
    test_a_zip_of_more_entries_than_are_read();
    test_an_mp4_box_of_impossible_size();
    test_an_ebml_length_that_runs_off_the_end();
    test_an_ebml_header_of_many_small_elements();
    test_counts_and_lengths_in_other_headers();
    test_text_that_ends_where_a_reader_looks_next();
    test_a_long_first_line_and_a_full_buffer_cut_in_a_character();
    test_random_bytes();
    test_random_bytes_after_every_signature();
    return failures != 0;
}
