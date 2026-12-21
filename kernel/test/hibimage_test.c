/* The hibernation image's checks (S1.2): a good image passes, and each
 * hostile one is refused with its own verdict. */
#include "core/hibimage.h"

#include <stdlib.h>
#include <string.h>

#include "ktest.h"

#define AT_TEST_PAGES 88u /* the header's page count, a byte to change */
#define RAM_BASE 0x40000000ull
#define RAM_BYTES (8ull << 30)
#define FIRMWARE_END 0x40200000ull

static const struct hib_expect board = {
    .build_id = {1, 2, 3},
    .volume_uuid = {9, 8, 7},
    .volume_log = 0x1234,
    .ram_base = RAM_BASE,
    .ram_bytes = RAM_BYTES,
    .firmware_end = FIRMWARE_END,
    .file_bytes = 4ull << 30,
};

/* A header for `pages` pages in chunks of 4, as a hibernating kernel on the
 * board would write it. */
static struct hib_header good(uint64_t pages) {
    struct hib_header h = {.version = HIB_VERSION};
    uint64_t file = 0;
    memcpy(h.build_id, board.build_id, HIB_BUILD_ID_BYTES);
    memcpy(h.volume_uuid, board.volume_uuid, HIB_UUID_BYTES);
    h.volume_log = board.volume_log;
    h.ram_base = RAM_BASE;
    h.ram_bytes = RAM_BYTES;
    h.pages = pages;
    h.restore_frame = FIRMWARE_END + 0x1000u;
    h.snapshot_hart = 3u;
    h.kernel_satp = 0x8000000000081234ull;
    (void)hib_layout(pages, 4u, &h, &file);
    h.stored_pages = pages; /* every chunk raw */
    return h;
}

static enum hib_verdict check(const struct hib_header *h, const struct hib_expect *want) {
    uint8_t page[HIB_HEADER_BYTES];
    struct hib_header out;
    hib_header_encode(h, page);
    return hib_header_check(page, want, &out);
}

static void test_a_good_header_passes_and_reads_back(void) {
    struct hib_header h = good(10), out;
    uint8_t page[HIB_HEADER_BYTES];
    hib_header_encode(&h, page);
    KTEST_CHECK(hib_header_check(page, &board, &out) == HIB_OK);
    KTEST_CHECK(out.pages == 10u && out.chunks == 3u && out.restore_frame == h.restore_frame);
    KTEST_CHECK(out.frames_offset == HIB_HEADER_BYTES && out.pages_offset % HIB_PAGE_BYTES == 0u);
    KTEST_CHECK(out.snapshot_hart == 3u && out.kernel_satp == 0x8000000000081234ull);
}

static void test_no_image_and_garbage_are_told_apart(void) {
    uint8_t page[HIB_HEADER_BYTES] = {0};
    struct hib_header out;
    KTEST_CHECK(hib_header_check(page, &board, &out) == HIB_NONE);
    memset(page, 0x5a, sizeof page);
    KTEST_CHECK(hib_header_check(page, &board, &out) == HIB_BAD_MAGIC);
}

static void test_a_changed_byte_fails_the_crc(void) {
    struct hib_header h = good(10), out;
    uint8_t page[HIB_HEADER_BYTES];
    hib_header_encode(&h, page);
    page[AT_TEST_PAGES]++;
    KTEST_CHECK(hib_header_check(page, &board, &out) == HIB_BAD_CRC);
}

static void test_another_kernel_memory_volume_or_log_is_refused(void) {
    struct hib_expect want = board;
    struct hib_header h = good(10);
    want.build_id[0]++;
    KTEST_CHECK(check(&h, &want) == HIB_OTHER_BUILD);
    want = board;
    want.ram_bytes = 4ull << 30;
    KTEST_CHECK(check(&h, &want) == HIB_OTHER_MEMORY);
    want = board;
    want.volume_uuid[0]++;
    KTEST_CHECK(check(&h, &want) == HIB_OTHER_VOLUME);
    want = board;
    want.volume_log++;
    KTEST_CHECK(check(&h, &want) == HIB_STALE);
    h.version = HIB_VERSION + 1u;
    KTEST_CHECK(check(&h, &board) == HIB_BAD_VERSION);
}

static void test_a_layout_not_the_canonical_one_is_refused(void) {
    struct hib_header h = good(10);
    h.pages_offset -= HIB_PAGE_BYTES; /* the pages over the CRC table */
    KTEST_CHECK(check(&h, &board) == HIB_BAD_LAYOUT);
    h = good(10);
    h.chunks = 2u;
    KTEST_CHECK(check(&h, &board) == HIB_BAD_LAYOUT);
    h = good(10);
    h.chunk_pages = 0u;
    KTEST_CHECK(check(&h, &board) == HIB_BAD_LAYOUT);
    h = good(10);
    h.pages = UINT64_MAX / 2u; /* sizes that overflow */
    KTEST_CHECK(check(&h, &board) == HIB_BAD_LAYOUT);
    h = good(10);
    h.pages = 0u;
    KTEST_CHECK(check(&h, &board) == HIB_BAD_LAYOUT);
}

static void test_a_file_too_short_is_truncated(void) {
    struct hib_expect want = board;
    struct hib_header h = good(10);
    want.file_bytes = h.pages_offset + 9u * HIB_PAGE_BYTES;
    KTEST_CHECK(check(&h, &want) == HIB_TRUNCATED);
    want.file_bytes += HIB_PAGE_BYTES;
    KTEST_CHECK(check(&h, &want) == HIB_OK);
}

/* Compressed chunks take fewer pages: the file needs only those, and no
 * header may claim more than raw or fewer than a page a chunk. */
static void test_the_stored_size_decides_the_fit(void) {
    struct hib_expect want = board;
    struct hib_header h = good(10);
    h.stored_pages = 4u;
    want.file_bytes = h.pages_offset + 4u * HIB_PAGE_BYTES;
    KTEST_CHECK(check(&h, &want) == HIB_OK);
    want.file_bytes -= 1u;
    KTEST_CHECK(check(&h, &want) == HIB_TRUNCATED);
    want.file_bytes = h.pages_offset - 1u;
    KTEST_CHECK(check(&h, &want) == HIB_TRUNCATED);
    h.stored_pages = 11u;
    KTEST_CHECK(check(&h, &board) == HIB_BAD_LAYOUT);
    h.stored_pages = 2u; /* three chunks */
    KTEST_CHECK(check(&h, &board) == HIB_BAD_LAYOUT);
}

/* A version 1 header, sound in every other way, is another version. */
static void test_version_one_is_refused(void) {
    struct hib_header h = good(10);
    h.version = 1u;
    KTEST_CHECK(check(&h, &board) == HIB_BAD_VERSION);
}

static void test_the_trampoline_page_must_be_usable(void) {
    struct hib_header h = good(10);
    h.restore_frame = RAM_BASE; /* the firmware's */
    KTEST_CHECK(check(&h, &board) == HIB_BAD_RESTORE);
    h.restore_frame = RAM_BASE + RAM_BYTES; /* past the end */
    KTEST_CHECK(check(&h, &board) == HIB_BAD_RESTORE);
    h.restore_frame = FIRMWARE_END + 0x800u; /* not a page */
    KTEST_CHECK(check(&h, &board) == HIB_BAD_RESTORE);
}

/* A frame table of `n` ascending frames above the firmware, its CRC set. */
static uint8_t *frames(struct hib_header *h, uint64_t n) {
    uint8_t *t = calloc(n, 8);
    for (uint64_t i = 0; i < n; i++) {
        uint64_t f = FIRMWARE_END + 0x10000u + i * HIB_PAGE_BYTES;
        for (int b = 0; b < 8; b++) {
            t[i * 8u + (uint64_t)b] = (uint8_t)(f >> (8 * b));
        }
    }
    h->frames_crc = hib_chunk_crc(t, n * 8u);
    return t;
}

static void test_the_frame_table(void) {
    struct hib_header h = good(4);
    uint8_t *t = frames(&h, 4);
    KTEST_CHECK(hib_frames_check(t, 32u, &h, &board) == HIB_OK);
    KTEST_CHECK(hib_frame(t, 1) == FIRMWARE_END + 0x11000u);
    KTEST_CHECK(hib_frames_check(t, 24u, &h, &board) == HIB_BAD_TABLE); /* short */
    t[8] ^= 0x10; /* out of order now, CRC no longer matches */
    KTEST_CHECK(hib_frames_check(t, 32u, &h, &board) == HIB_BAD_TABLE);
    free(t);
}

static void test_bad_frames_with_a_right_crc_are_refused(void) {
    struct hib_header h = good(4);
    uint8_t *t = frames(&h, 4);
    memcpy(t + 8, t, 8); /* a duplicate: not ascending */
    h.frames_crc = hib_chunk_crc(t, 32u);
    KTEST_CHECK(hib_frames_check(t, 32u, &h, &board) == HIB_BAD_FRAMES);
    free(t);
    t = frames(&h, 4);
    memset(t, 0, 8); /* frame 0: the firmware's */
    h.frames_crc = hib_chunk_crc(t, 32u);
    KTEST_CHECK(hib_frames_check(t, 32u, &h, &board) == HIB_BAD_FRAMES);
    free(t);
    h = good(4);
    t = frames(&h, 4);
    h.restore_frame = hib_frame(t, 2); /* over a page being restored */
    KTEST_CHECK(hib_frames_check(t, 32u, &h, &board) == HIB_BAD_FRAMES);
    free(t);
}

/* A table for good(10): chunks of 4, 4 and 2 pages; the first raw, the
 * second compressed into one page, the third raw. */
static void make_table(struct hib_header *h, uint8_t table[48], const uint8_t *pages) {
    const struct hib_chunk entries[3] = {
        {hib_chunk_crc(pages, 4u * HIB_PAGE_BYTES), 0u, 4u},
        {hib_chunk_crc(pages, 4u * HIB_PAGE_BYTES), 1000u, 1u},
        {hib_chunk_crc(pages, 2u * HIB_PAGE_BYTES), 0u, 2u},
    };
    for (uint32_t i = 0; i < 3u; i++) {
        hib_chunk_put(table, i, &entries[i]);
    }
    h->stored_pages = 7u;
    h->chunks_crc = hib_chunk_crc(table, 48u);
}

static void test_the_chunk_table(void) {
    struct hib_header h = good(10);
    uint8_t pages[4 * HIB_PAGE_BYTES], table[48];
    struct hib_chunk c;
    memset(pages, 0x3c, sizeof pages);
    make_table(&h, table, pages);
    KTEST_CHECK(hib_chunks_check(table, 48u, &h) == HIB_OK);
    KTEST_CHECK(hib_chunks_check(table, 47u, &h) == HIB_BAD_TABLE);
    hib_chunk_get(table, 1u, &c);
    KTEST_CHECK(c.stored_bytes == 1000u && c.stored_pages == 1u);
    KTEST_CHECK(hib_chunk_pages(&h, 0u) == 4u && hib_chunk_pages(&h, 2u) == 2u && hib_chunk_pages(&h, 3u) == 0u);
    KTEST_CHECK(hib_chunk_check(table, 1u, pages, sizeof pages) == HIB_OK);
    pages[100] ^= 1u;
    KTEST_CHECK(hib_chunk_check(table, 1u, pages, sizeof pages) == HIB_BAD_CHUNK);
}

/* Changes `field` of entry `i` (0 crc, 1 bytes, 2 pages, 3 reserved) and
 * reseals the table, so only the entry's sense can refuse it. */
static enum hib_verdict with_entry(uint32_t i, uint32_t field, uint32_t value, uint64_t stored) {
    struct hib_header h = good(10);
    uint8_t pages[4 * HIB_PAGE_BYTES] = {0}, table[48];
    make_table(&h, table, pages);
    memcpy(table + i * 16u + field * 4u, &value, 4); /* little-endian host */
    h.stored_pages = stored;
    h.chunks_crc = hib_chunk_crc(table, 48u);
    return hib_chunks_check(table, 48u, &h);
}

static void test_entries_that_do_not_add_up_are_refused(void) {
    KTEST_CHECK(with_entry(0u, 3u, 0u, 7u) == HIB_OK);          /* the control */
    KTEST_CHECK(with_entry(0u, 3u, 1u, 7u) == HIB_BAD_TABLE);   /* reserved not 0 */
    KTEST_CHECK(with_entry(0u, 2u, 3u, 6u) == HIB_BAD_TABLE);   /* raw, fewer pages than the chunk */
    KTEST_CHECK(with_entry(1u, 2u, 4u, 10u) == HIB_BAD_TABLE);  /* compressed, as many pages as raw */
    KTEST_CHECK(with_entry(1u, 2u, 0u, 6u) == HIB_BAD_TABLE);   /* compressed into nothing */
    KTEST_CHECK(with_entry(1u, 1u, 4097u, 7u) == HIB_BAD_TABLE); /* more bytes than its page */
    KTEST_CHECK(with_entry(1u, 2u, 2u, 8u) == HIB_BAD_TABLE);   /* 1000 bytes do not reach a second page */
    KTEST_CHECK(with_entry(0u, 3u, 0u, 8u) == HIB_BAD_TABLE);   /* the sum is not the header's */
}

static void test_every_verdict_has_a_name(void) {
    for (int v = HIB_OK; v <= HIB_BAD_CHUNK; v++) {
        KTEST_CHECK(strcmp(hib_verdict_name((enum hib_verdict)v), "an unknown verdict") != 0);
    }
    KTEST_CHECK(strcmp(hib_verdict_name((enum hib_verdict)99), "an unknown verdict") == 0);
}

int main(void) {
    KTEST_RUN(test_a_good_header_passes_and_reads_back);
    KTEST_RUN(test_no_image_and_garbage_are_told_apart);
    KTEST_RUN(test_a_changed_byte_fails_the_crc);
    KTEST_RUN(test_another_kernel_memory_volume_or_log_is_refused);
    KTEST_RUN(test_a_layout_not_the_canonical_one_is_refused);
    KTEST_RUN(test_a_file_too_short_is_truncated);
    KTEST_RUN(test_the_trampoline_page_must_be_usable);
    KTEST_RUN(test_the_frame_table);
    KTEST_RUN(test_bad_frames_with_a_right_crc_are_refused);
    KTEST_RUN(test_the_stored_size_decides_the_fit);
    KTEST_RUN(test_version_one_is_refused);
    KTEST_RUN(test_the_chunk_table);
    KTEST_RUN(test_entries_that_do_not_add_up_are_refused);
    KTEST_RUN(test_every_verdict_has_a_name);
    return ktest_failures();
}
