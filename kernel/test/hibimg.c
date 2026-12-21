/* hibimg — what a hibernation image holds, and whether every part of it is
 * whole (S1.2): `hibimg <image>`.
 *
 * It cannot know which kernel, machine or disk the image is for, so it holds
 * the image against its own header for those, and checks the rest as a boot
 * would: the layout against the file's size, the frame table, the CRC table,
 * and every chunk of pages. Exit 0 when all of it is whole. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/hibimage.h"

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
    printf("version %u, %llu pages in %u chunks of %u, file %llu bytes\n", h->version,
           (unsigned long long)h->pages, h->chunks, h->chunk_pages, (unsigned long long)size);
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

/* Every chunk of pages against its CRC. */
static int check_chunks(FILE *f, const struct hib_header *h, const uint8_t *crcs) {
    uint64_t chunk_bytes = (uint64_t)h->chunk_pages * HIB_PAGE_BYTES;
    for (uint32_t i = 0; i < h->chunks; i++) {
        uint64_t first = (uint64_t)i * h->chunk_pages;
        uint64_t pages = h->pages - first < h->chunk_pages ? h->pages - first : h->chunk_pages;
        uint8_t *data = read_at(f, h->pages_offset + (uint64_t)i * chunk_bytes, pages * HIB_PAGE_BYTES);
        enum hib_verdict v = data == NULL ? HIB_TRUNCATED : hib_chunk_check(crcs, i, data, pages * HIB_PAGE_BYTES);
        free(data);
        if (v != HIB_OK) {
            printf("chunk %u: ", i);
            return fail("pages", v);
        }
    }
    printf("all %u chunks whole\n", h->chunks);
    return 0;
}

/* The two tables, then the chunks. */
static int check_tables(FILE *f, const struct hib_header *h, const struct hib_expect *want) {
    uint8_t *frames = read_at(f, h->frames_offset, h->crcs_offset - h->frames_offset);
    uint8_t *crcs = read_at(f, h->crcs_offset, h->pages_offset - h->crcs_offset);
    enum hib_verdict v = frames == NULL || crcs == NULL ? HIB_TRUNCATED
                                                        : hib_frames_check(frames, h->crcs_offset - h->frames_offset, h, want);
    int rc;
    v = v != HIB_OK ? v : hib_crcs_check(crcs, h->pages_offset - h->crcs_offset, h);
    rc = v != HIB_OK ? fail("tables", v) : check_chunks(f, h, crcs);
    if (rc == 0) {
        printf("frames %#llx to %#llx\n", (unsigned long long)hib_frame(frames, 0),
               (unsigned long long)hib_frame(frames, h->pages - 1u));
    }
    free(frames);
    free(crcs);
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
