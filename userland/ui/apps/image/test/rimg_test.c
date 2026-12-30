/* rimg: a document written and read back without loss, and — the file being
 * whoever's it is — every way a file can lie about itself refused, with
 * nothing read or written out of bounds: cut short at every length, every
 * byte of its header and entries changed, sizes, counts, offsets and
 * lengths that are not so, runs that give too many pixels or too few.
 * (CLAUDE.md Rule 25: the file-parser class — a crafted file's sizes used
 * unchecked, integer overflow in size arithmetic, decompression that
 * overruns or asks for unbounded memory.) Every file is handed to the
 * decoder in a buffer of exactly its length, so that a read past the end is
 * one the address sanitizer sees. */
#include "rimg.h"

#include <stdlib.h>
#include <string.h>

#include "check.h"
#include "png.h"

#define ENTRIES RIMG_HEADER
#define RAW 0u
#define RUNS 1u

static void put32(uint8_t *at, uint32_t v) {
    at[0] = (uint8_t)v, at[1] = (uint8_t)(v >> 8), at[2] = (uint8_t)(v >> 16), at[3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t *at, uint64_t v) {
    put32(at, (uint32_t)v), put32(at + 4, (uint32_t)(v >> 32));
}

/* The check sum made right again after a field was changed, so that the field itself is what is tested. */
static void seal(uint8_t *file, uint32_t layers) {
    uint32_t crc = png_crc32(0, file, RIMG_HEADER - 4u);
    put32(file + RIMG_HEADER - 4u, png_crc32(crc, file + ENTRIES, (size_t)layers * RIMG_ENTRY));
}

/* The bytes decoded from a buffer of exactly their length; the document is ended again. */
static enum rimg_error decode_exactly(const uint8_t *bytes, size_t n) {
    uint8_t *exact = malloc(n != 0 ? n : 1u);
    struct document d;
    enum rimg_error error;
    memcpy(exact, bytes, n);
    error = rimg_decode(exact, n, &d);
    CHECK(error == RIMG_OK || (d.count == 0 && d.width == 0)); /* a refused file leaves no document */
    doc_end(&d);
    free(exact);
    return error;
}

/* A 5 x 4 document of three layers: one of a single colour, one where every pixel differs, one of both. */
static struct document three_layers(void) {
    struct document d;
    CHECK(doc_begin(&d, 5, 4) && doc_add(&d, "flat") && doc_add(&d, "noise") && doc_add(&d, "a name of exactly 31 characters"));
    for (uint32_t i = 0; i < 20u; i++) {
        d.layer[0].px[i] = 0x80112233u;
        d.layer[1].px[i] = i * 2654435761u;
        d.layer[2].px[i] = i < 13u ? 0u : 0xff000000u + i;
    }
    d.layer[1].opacity = 37, d.layer[1].blend = BLEND_SCREEN, d.layer[1].visible = false;
    d.layer[2].blend = BLEND_MULTIPLY, d.layer[2].opacity = 0;
    d.active = 1;
    return d;
}

static bool same_documents(const struct document *a, const struct document *b) {
    bool same = a->width == b->width && a->height == b->height && a->count == b->count && a->active == b->active;
    for (uint32_t i = 0; same && i < a->count; i++) {
        const struct layer *x = &a->layer[i], *y = &b->layer[i];
        same = x->opacity == y->opacity && x->blend == y->blend && x->visible == y->visible && strcmp(x->name, y->name) == 0 &&
               memcmp(x->px, y->px, doc_pixels(a) * sizeof *x->px) == 0;
    }
    return same;
}

static void test_there_and_back(void) {
    struct document d = three_layers(), back;
    size_t n = 0;
    uint8_t *file = rimg_encode(&d, &n);
    CHECK(file != NULL && rimg_is(file, n) && n > ENTRIES + 3u * RIMG_ENTRY);
    CHECK(n < ENTRIES + 3u * RIMG_ENTRY + 3u * 80u); /* the flat layer went as runs: shorter than raw */
    CHECK(file != NULL && rimg_decode(file, n, &back) == RIMG_OK && same_documents(&d, &back));
    CHECK(strlen(back.layer[2].name) == LAYER_NAME - 1u); /* the longest name there is keeps its end */
    doc_end(&back);
    free(file);
    doc_end(&d);
}

/* A width x 1 document whose pixels are `same` alike and then all different, there and back. */
static bool survives(int32_t width, int32_t same) {
    struct document d, back;
    size_t n = 0;
    uint8_t *file;
    bool ok;
    CHECK(doc_begin(&d, width, 1) && doc_add(&d, "runs"));
    for (int32_t i = 0; i < width; i++) {
        d.layer[0].px[i] = i < same ? 0xffabcdefu : (uint32_t)i;
    }
    file = rimg_encode(&d, &n);
    ok = file != NULL && rimg_decode(file, n, &back) == RIMG_OK && same_documents(&d, &back);
    doc_end(&back), doc_end(&d);
    free(file);
    return ok;
}

static void test_runs_of_every_length(void) {
    static const int32_t lengths[] = {0, 1, 2, 3, 127, 128, 129, 130, 131, 257, 258, 259, 600};
    for (size_t i = 0; i < sizeof lengths / sizeof lengths[0]; i++) {
        CHECK(survives(600, lengths[i]));
    }
    CHECK(survives(1, 0) && survives(1, 1) && survives(2, 2) && survives(129, 0) && survives(128, 0) && survives(130, 1));
}

static void test_what_is_not_written(void) {
    struct document d;
    size_t n = 7;
    CHECK(doc_begin(&d, 3, 3));
    CHECK(rimg_encode(&d, &n) == NULL && n == 0); /* no layer */
    CHECK(doc_add(&d, "x"));
    d.active = 4;
    CHECK(rimg_encode(&d, &n) == NULL && n == 0);
    d.active = 0, d.width = DOC_SIDE_MAX + 1;
    CHECK(rimg_encode(&d, &n) == NULL);
    d.width = 3;
    doc_end(&d);
}

static void test_other_files(void) {
    static const uint8_t png[] = {137, 'P', 'N', 'G', 13, 10, 26, 10, 0, 0, 0, 13};
    static const uint8_t nearly[] = {'R', 'I', 'M', 'F', 1, 0, 0, 0};
    CHECK(!rimg_is(png, sizeof png) && !rimg_is(nearly, sizeof nearly) && !rimg_is((const uint8_t *)"RIM", 3));
    CHECK(decode_exactly(png, sizeof png) == RIMG_NOT_RIMG && decode_exactly(nearly, sizeof nearly) == RIMG_NOT_RIMG);
    CHECK(decode_exactly(png, 0) == RIMG_NOT_RIMG && decode_exactly(png, 1) == RIMG_NOT_RIMG);
    for (unsigned error = RIMG_TRUNCATED; error < RIMG_ERRORS; error++) {
        CHECK(rimg_error_text((enum rimg_error)error)[0] != '\0');
    }
    CHECK(rimg_error_text(RIMG_OK)[0] == '\0' && rimg_error_text(RIMG_ERRORS)[0] == '\0');
}

/* ── the hostile file ──────────────────────────────────────────────────── */

static void test_cut_short_at_every_length(void) {
    struct document d = three_layers();
    size_t n = 0;
    uint8_t *file = rimg_encode(&d, &n);
    for (size_t cut = 0; file != NULL && cut < n; cut++) {
        enum rimg_error error = decode_exactly(file, cut);
        CHECK(error != RIMG_OK);
        CHECK(cut < 4u || error == RIMG_TRUNCATED); /* once it is known to be ours, short is what it is called */
    }
    CHECK(file != NULL && decode_exactly(file, n) == RIMG_OK);
    free(file);
    doc_end(&d);
}

static void test_every_byte_of_the_head_changed(void) {
    struct document d = three_layers();
    size_t n = 0;
    uint8_t *file = rimg_encode(&d, &n);
    for (size_t i = 0; file != NULL && i < ENTRIES + 3u * RIMG_ENTRY; i++) {
        for (unsigned bit = 0; bit < 8u; bit++) {
            file[i] ^= (uint8_t)(1u << bit);
            CHECK(decode_exactly(file, n) != RIMG_OK); /* the check sum, if nothing sooner */
            file[i] ^= (uint8_t)(1u << bit);
        }
    }
    free(file);
    doc_end(&d);
}

/* The three-layer file with one 32-bit field given another value and the check sum made right; what the decoder says. */
static enum rimg_error with_field(size_t at, uint32_t value) {
    struct document d = three_layers();
    size_t n = 0;
    uint8_t *file = rimg_encode(&d, &n);
    enum rimg_error error;
    put32(file + at, value);
    seal(file, 3);
    error = decode_exactly(file, n);
    free(file);
    doc_end(&d);
    return error;
}

static void test_a_header_that_lies(void) {
    CHECK(with_field(4, 2) == RIMG_VERSION_NEW && with_field(4, 0) == RIMG_VERSION_NEW);
    CHECK(with_field(8, 0) == RIMG_TOO_LARGE && with_field(12, 0) == RIMG_TOO_LARGE);
    CHECK(with_field(8, DOC_SIDE_MAX + 1u) == RIMG_TOO_LARGE && with_field(12, 0xffffffffu) == RIMG_TOO_LARGE);
    CHECK(with_field(8, 0x80000000u) == RIMG_TOO_LARGE && with_field(8, 0xffffffffu) == RIMG_TOO_LARGE);
    CHECK(with_field(8, 6) == RIMG_DAMAGED);          /* a width that is allowed but not the pixels' */
    CHECK(with_field(8, 4096) == RIMG_DAMAGED);       /* nor is memory asked for 4096 x 4 x 3 pixels first: the lengths say no */
    CHECK(with_field(16, 0) == RIMG_TOO_LARGE && with_field(16, DOC_LAYERS_MAX + 1u) == RIMG_TOO_LARGE);
    CHECK(with_field(16, 0xffffffffu) == RIMG_TOO_LARGE);
    CHECK(with_field(16, 2) == RIMG_DAMAGED);         /* fewer layers than there are: the check sum is of other entries */
    CHECK(with_field(20, 3) == RIMG_DAMAGED && with_field(20, 0xffffffffu) == RIMG_DAMAGED); /* an active layer that is none */
    CHECK(with_field(24, 1) == RIMG_DAMAGED);
    CHECK(with_field(20, 2) == RIMG_OK);              /* and a field changed to what is allowed is taken */
}

static void test_a_side_within_limits_and_an_area_past_them(void) {
    struct document d = three_layers();
    size_t n = 0;
    uint8_t *file = rimg_encode(&d, &n);
    put32(file + 8, DOC_SIDE_MAX), put32(file + 12, DOC_SIDE_MAX); /* 67 megapixels a layer */
    seal(file, 3);
    CHECK(decode_exactly(file, n) == RIMG_TOO_LARGE);
    put32(file + 8, 4096), put32(file + 12, 4096), put32(file + 16, 5); /* 16 megapixels a layer, 80 in all */
    seal(file, 3);
    CHECK(decode_exactly(file, n) == RIMG_TOO_LARGE);
    put32(file + 16, 64), put32(file + 8, 5), put32(file + 12, 4); /* more layers than the file has entries for */
    CHECK(decode_exactly(file, n) == RIMG_TRUNCATED);
    free(file);
    doc_end(&d);
}

static void test_an_entry_that_lies(void) {
    size_t second = ENTRIES + RIMG_ENTRY; /* the raw layer's entry */
    CHECK(with_field(second, 101) == RIMG_DAMAGED && with_field(second, 0xffffffffu) == RIMG_DAMAGED); /* opacity */
    CHECK(with_field(second + 4, BLENDS) == RIMG_DAMAGED);  /* blend */
    CHECK(with_field(second + 8, 2) == RIMG_DAMAGED && with_field(second + 8, 0x80000001u) == RIMG_DAMAGED); /* flags */
    CHECK(with_field(second + 12, 2) == RIMG_DAMAGED);      /* encoding */
    CHECK(with_field(second + 12, RUNS) == RIMG_DAMAGED);   /* raw pixels read as runs give the wrong count */
    CHECK(with_field(ENTRIES + 12, RAW) == RIMG_DAMAGED);   /* runs called raw: not the length raw has */
    CHECK(with_field(second + 16, 0) == RIMG_DAMAGED);      /* pixels inside the header */
    CHECK(with_field(second + 16, ENTRIES + 3u * RIMG_ENTRY - 1u) == RIMG_DAMAGED); /* or inside the entries */
    CHECK(with_field(second + 16, 100000) == RIMG_TRUNCATED); /* or past the end */
    CHECK(with_field(second + 20, 1) == RIMG_TRUNCATED);    /* an offset of 4 GiB and more */
    CHECK(with_field(second + 20, 0xffffffffu) == RIMG_TRUNCATED);
    CHECK(with_field(second + 24, 79) == RIMG_DAMAGED && with_field(second + 24, 81) == RIMG_DAMAGED); /* raw is 80 */
    CHECK(with_field(second + 24, 0) == RIMG_DAMAGED);
    CHECK(with_field(second + 28, 1) == RIMG_DAMAGED && with_field(second + 28, 0xffffffffu) == RIMG_DAMAGED); /* a length of 4 GiB and more */
    CHECK(with_field(ENTRIES + 24, 4) == RIMG_DAMAGED);     /* runs too short to hold a run */
    CHECK(with_field(ENTRIES + 24, 101) == RIMG_DAMAGED);   /* and longer than 5 bytes a pixel could be */
}

/* A file of one run-packed layer width x 1, its pixels' bytes as given. */
static enum rimg_error with_runs(uint32_t width, const uint8_t *runs, size_t length) {
    uint8_t file[ENTRIES + RIMG_ENTRY + 64] = {'R', 'I', 'M', 'G'};
    put32(file + 4, RIMG_VERSION), put32(file + 8, width), put32(file + 12, 1), put32(file + 16, 1);
    put32(file + ENTRIES, 100), put32(file + ENTRIES + 8, 1), put32(file + ENTRIES + 12, RUNS);
    put64(file + ENTRIES + 16, ENTRIES + RIMG_ENTRY), put64(file + ENTRIES + 24, length);
    memcpy(file + ENTRIES + RIMG_ENTRY, runs, length);
    seal(file, 1);
    return decode_exactly(file, ENTRIES + RIMG_ENTRY + length);
}

static void test_runs_that_lie(void) {
    static const uint8_t three[] = {129, 1, 2, 3, 4};                 /* one pixel three times */
    static const uint8_t too_many[] = {130, 1, 2, 3, 4};              /* four pixels for a layer of three */
    static const uint8_t far_too_many[] = {255, 1, 2, 3, 4};          /* 129 of them */
    static const uint8_t too_few[] = {128, 1, 2, 3, 4};               /* two */
    static const uint8_t literal[] = {2, 1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0};
    static const uint8_t literal_over[] = {3, 1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0}; /* says four pixels, has three */
    static const uint8_t literal_many[] = {5, 1, 0, 0, 0, 2, 0, 0, 0, 3, 0, 0, 0, 4, 0, 0, 0, 5, 0, 0, 0, 6, 0, 0, 0, 0};
    static const uint8_t cut_pixel[] = {128, 1, 2, 3, 4, 0, 9, 9};    /* ends in the middle of a pixel */
    static const uint8_t cut_control[] = {128, 1, 2, 3, 4, 0};        /* ends after a control byte */
    static const uint8_t after_full[] = {129, 1, 2, 3, 4, 128, 1, 2, 3, 4}; /* goes on after the layer is full */
    CHECK(with_runs(3, three, sizeof three) == RIMG_OK && with_runs(3, literal, sizeof literal) == RIMG_OK);
    CHECK(with_runs(3, too_many, sizeof too_many) == RIMG_DAMAGED);
    CHECK(with_runs(3, far_too_many, sizeof far_too_many) == RIMG_DAMAGED);
    CHECK(with_runs(3, too_few, sizeof too_few) == RIMG_DAMAGED);
    CHECK(with_runs(3, literal_over, sizeof literal_over) == RIMG_DAMAGED);
    CHECK(with_runs(3, literal_many, sizeof literal_many - 1u) == RIMG_DAMAGED);
    CHECK(with_runs(3, cut_pixel, sizeof cut_pixel) == RIMG_DAMAGED);
    CHECK(with_runs(3, cut_control, sizeof cut_control) == RIMG_DAMAGED);
    CHECK(with_runs(3, after_full, sizeof after_full) == RIMG_DAMAGED);
    CHECK(with_runs(3, three, 4) == RIMG_DAMAGED && with_runs(3, three, 0) == RIMG_DAMAGED);
    CHECK(with_runs(129, far_too_many, sizeof far_too_many) == RIMG_OK); /* the longest run there is, exactly filling a layer */
    CHECK(with_runs(130, far_too_many, sizeof far_too_many) == RIMG_DAMAGED);
    /* A few bytes that say they are 8192 pixels are refused by their length, before any memory is asked for. */
    CHECK(with_runs(DOC_SIDE_MAX, far_too_many, sizeof far_too_many) == RIMG_DAMAGED);
}

int main(void) {
    RUN(test_there_and_back);
    RUN(test_runs_of_every_length);
    RUN(test_what_is_not_written);
    RUN(test_other_files);
    RUN(test_cut_short_at_every_length);
    RUN(test_every_byte_of_the_head_changed);
    RUN(test_a_header_that_lies);
    RUN(test_a_side_within_limits_and_an_area_past_them);
    RUN(test_an_entry_that_lies);
    RUN(test_runs_that_lie);
    return check_failures != 0;
}
