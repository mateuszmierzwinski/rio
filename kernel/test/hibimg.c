/* hibimg — what a hibernation image holds, and whether every part of it is
 * whole (S1.2, S2.2): `hibimg <image>`.
 *
 * It cannot know which kernel, machine or disk the image is for, so it holds
 * the image against its own header for those, and checks the rest as a boot
 * would: the layout against the file's size, the frame table, the chunk
 * table, and every chunk of pages, decompressed where it was compressed.
 * Exit 0 when all of it is whole. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/hibimage.h"
#include "core/lzblock.h"

static int fail(const char *what, enum hib_verdict v) {
    printf("%s: %s\n", what, hib_verdict_name(v));
    return 1;
}

/* Reads `bytes` at `offset`, into memory the caller frees; NULL on error. */
static uint8_t *read_at(FILE *f, uint64_t offset, uint64_t bytes) {
    uint8_t *p = malloc(bytes == 0u ? 1u : bytes);
    if (p == NULL || fseek(f, (long)offset, SEEK_SET) != 0 || fread(p, 1, bytes, f) != bytes) {
        free(p);
        return NULL;
    }
    return p;
}

/* What the header says, then the expectation taken from it. */
static void describe(const struct hib_header *h, struct hib_expect *want, uint64_t size) {
    printf("version %u, %llu pages in %u chunks of %u, stored in %llu pages, file %llu bytes\n", h->version,
           (unsigned long long)h->pages, h->chunks, h->chunk_pages, (unsigned long long)h->stored_pages,
           (unsigned long long)size);
    printf("RAM %#llx + %llu MiB, trampoline %#llx, volume log %#llx, snapshot at %llu ms\n",
           (unsigned long long)h->ram_base, (unsigned long long)(h->ram_bytes >> 20),
           (unsigned long long)h->restore_frame, (unsigned long long)h->volume_log,
           (unsigned long long)(h->snapshot_ns / 1000000u));
    memcpy(want->build_id, h->build_id, HIB_BUILD_ID_BYTES);
    memcpy(want->volume_uuid, h->volume_uuid, HIB_UUID_BYTES);
    want->volume_log = h->volume_log;
    want->ram_base = h->ram_base;
    want->ram_bytes = h->ram_bytes;
    want->firmware_end = h->ram_base;
    want->file_bytes = size;
}

/* A chunk's pages, uncompressed, from its stored bytes at `at`; NULL when
 * they cannot be read or do not decompress to the chunk's size. */
static uint8_t *chunk_pages(FILE *f, const struct hib_chunk *c, uint64_t at, uint64_t raw) {
    uint8_t *packed = read_at(f, at, (uint64_t)c->stored_pages * HIB_PAGE_BYTES);
    uint8_t *pages;
    if (packed == NULL || c->stored_bytes == 0u) {
        return packed;
    }
    pages = malloc(raw);
    if (pages != NULL && lzb_decompress(packed, c->stored_bytes, pages, raw) != 0) {
        free(pages);
        pages = NULL;
    }
    free(packed);
    return pages;
}

/* Every chunk, at its place, against its CRC. */
static int check_chunks(FILE *f, const struct hib_header *h, const uint8_t *table) {
    uint64_t at = h->pages_offset;
    uint32_t compressed = 0;
    for (uint32_t i = 0; i < h->chunks; i++) {
        struct hib_chunk c;
        uint64_t raw = hib_chunk_pages(h, i) * HIB_PAGE_BYTES;
        uint8_t *data;
        enum hib_verdict v;
        hib_chunk_get(table, i, &c);
        data = chunk_pages(f, &c, at, raw);
        v = data == NULL ? HIB_BAD_CHUNK : hib_chunk_check(table, i, data, raw);
        free(data);
        if (v != HIB_OK) {
            printf("chunk %u: ", i);
            return fail("pages", v);
        }
        compressed += c.stored_bytes != 0u ? 1u : 0u;
        at += (uint64_t)c.stored_pages * HIB_PAGE_BYTES;
    }
    printf("all %u chunks whole, %u compressed; %llu of %llu pages stored (%llu%%)\n", h->chunks, compressed,
           (unsigned long long)h->stored_pages, (unsigned long long)h->pages,
           (unsigned long long)(h->stored_pages * 100u / h->pages));
    return 0;
}

/* The two tables, then the chunks. */
static int check_tables(FILE *f, const struct hib_header *h, const struct hib_expect *want) {
    uint64_t frames_bytes = h->chunks_offset - h->frames_offset;
    uint64_t table_bytes = h->pages_offset - h->chunks_offset;
    uint8_t *frames = read_at(f, h->frames_offset, frames_bytes);
    uint8_t *table = read_at(f, h->chunks_offset, table_bytes);
    enum hib_verdict v =
        frames == NULL || table == NULL ? HIB_TRUNCATED : hib_frames_check(frames, frames_bytes, h, want);
    int rc;
    v = v != HIB_OK ? v : hib_chunks_check(table, table_bytes, h);
    rc = v != HIB_OK ? fail("tables", v) : check_chunks(f, h, table);
    if (rc == 0) {
        printf("frames %#llx to %#llx\n", (unsigned long long)hib_frame(frames, 0),
               (unsigned long long)hib_frame(frames, h->pages - 1u));
    }
    free(frames);
    free(table);
    return rc;
}

int main(int argc, char **argv) {
    FILE *f = argc == 2 ? fopen(argv[1], "rb") : NULL;
    uint8_t page[HIB_HEADER_BYTES];
    struct hib_header h;
    struct hib_expect want;
    enum hib_verdict v;
    long size;
    if (f == NULL || fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0 || fread(page, 1, sizeof page, f) != sizeof page) {
        fprintf(stderr, "usage: %s <image>  (a readable file of a page or more)\n", argv[0]);
        return 2;
    }
    hib_header_decode(page, &h);
    describe(&h, &want, (uint64_t)size);
    v = hib_header_check(page, &want, &h);
    return v != HIB_OK ? fail("header", v) : check_tables(f, &h, &want);
}
