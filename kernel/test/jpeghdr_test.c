/* jpeghdr: a JPEG's headers read into what a decoder is set up from; nothing read past the bytes. */
#include "core/jpeghdr.h"

#include <string.h>

#include "core/errno.h"
#include "ktest.h"
#include "jpeghdr_pictures.h"

static void test_a_picture_halved_both_ways(void) {
    struct jpeg_header h;
    KTEST_CHECK(jpeg_header_parse(PICTURE_420, sizeof PICTURE_420, &h) == KERR_OK);
    KTEST_CHECK(h.width == 16 && h.height == 16 && h.components == 3 && jpeg_header_sampling(&h) == JPEG_420);
    KTEST_CHECK(h.component[0].h == 2 && h.component[0].v == 2 && h.component[1].quant == 1 && h.component[1].dc == 1 && h.component[0].ac == 0);
    KTEST_CHECK(h.quant[0].present && h.quant[1].present && !h.quant[2].present && h.quant[0].value[0] != 0);
    KTEST_CHECK(h.dc[0].present && h.ac[1].present && h.dc[0].nsymbols == 12 && h.ac[0].nsymbols == 162 && h.restart_interval == 0);
    KTEST_CHECK(h.data_at > 100u && h.data_at < sizeof PICTURE_420 && PICTURE_420[h.data_at - 1u] == 0x00); /* the scan header's last byte: Ah/Al */
}

static void test_other_samplings(void) {
    struct jpeg_header h;
    KTEST_CHECK(jpeg_header_parse(PICTURE_422, sizeof PICTURE_422, &h) == KERR_OK && h.width == 32 && h.height == 8);
    KTEST_CHECK(jpeg_header_sampling(&h) == JPEG_422 && h.component[0].h == 2 && h.component[0].v == 1);
    KTEST_CHECK(jpeg_header_parse(PICTURE_GREY, sizeof PICTURE_GREY, &h) == KERR_OK && h.components == 1 && jpeg_header_sampling(&h) == JPEG_400);
    h.component[0].h = 4;
    KTEST_CHECK(jpeg_header_sampling(&h) == JPEG_400);
    KTEST_CHECK(jpeg_header_parse(PICTURE_PROGRESSIVE, sizeof PICTURE_PROGRESSIVE, &h) == KERR_NOSYS); /* not baseline: said, not tried */
}

/* A camera's picture commonly has no Huffman tables: the standard's own stand in. */
static void test_the_standard_tables(void) {
    static uint8_t bare[sizeof PICTURE_420];
    struct jpeg_header h, with;
    uint32_t n = 0;
    for (uint32_t at = 2; at + 4u <= sizeof PICTURE_420;) { /* the same picture with its DHT segments left out */
        uint32_t len = (uint32_t)PICTURE_420[at + 2u] << 8 | PICTURE_420[at + 3u];
        if (PICTURE_420[at + 1u] == 0xdau) {
            memcpy(bare + n, PICTURE_420 + at, sizeof PICTURE_420 - at);
            n += (uint32_t)sizeof PICTURE_420 - at;
            break;
        }
        if (PICTURE_420[at + 1u] != 0xc4u) {
            memcpy(bare + n, PICTURE_420 + at, 2u + len);
            n += 2u + len;
        }
        at += 2u + len;
    }
    memmove(bare + 2, bare, n);
    bare[0] = 0xff, bare[1] = 0xd8, n += 2u;
    KTEST_CHECK(jpeg_header_parse(bare, n, &h) == KERR_OK && !h.dc[0].present && !h.ac[1].present);
    jpeg_header_standard_tables(&h);
    KTEST_CHECK(h.dc[0].present && h.dc[1].present && h.ac[0].present && h.ac[1].present);
    KTEST_CHECK(h.dc[0].nsymbols == 12 && h.ac[0].nsymbols == 162 && h.ac[1].nsymbols == 162 && h.ac[0].counts[15] == 0x7d);
    KTEST_CHECK(jpeg_header_parse(PICTURE_420, sizeof PICTURE_420, &with) == KERR_OK);
    KTEST_CHECK(memcmp(with.ac[0].symbols, h.ac[0].symbols, 162) == 0 && memcmp(with.dc[1].counts, h.dc[1].counts, 16) == 0); /* the encoder used the standard's */
    with.dc[0].counts[0] = 9;
    jpeg_header_standard_tables(&with);
    KTEST_CHECK(with.dc[0].counts[0] == 9); /* a table the picture brought is left alone */
}

/* The bytes are a camera's, or anybody's: cut anywhere, or lying about their lengths, they are refused and never read past. */
static void test_hostile_bytes(void) {
    static uint8_t bad[sizeof PICTURE_420];
    struct jpeg_header h, good;
    KTEST_CHECK(jpeg_header_parse(PICTURE_420, sizeof PICTURE_420, &good) == KERR_OK);
    for (uint32_t n = 0; n < good.data_at; n++) {
        KTEST_CHECK(jpeg_header_parse(PICTURE_420, n, &h) == KERR_INVAL);
    }
    KTEST_CHECK(jpeg_header_parse(PICTURE_420, good.data_at, &h) == KERR_OK); /* the headers alone are enough for the headers */
    KTEST_CHECK(jpeg_header_parse((const uint8_t *)"GIF89a..", 8, &h) == KERR_INVAL);
    for (uint32_t at = 2; at < good.data_at; at++) { /* every byte of the headers spoilt in turn: any answer but a read past the end */
        int rc;
        memcpy(bad, PICTURE_420, sizeof bad);
        bad[at] ^= 0xffu;
        rc = jpeg_header_parse(bad, sizeof bad, &h);
        KTEST_CHECK(rc == KERR_OK || rc == KERR_INVAL || rc == KERR_NOSYS);
        KTEST_CHECK(rc != KERR_OK || (h.data_at <= sizeof bad && h.components <= JPEG_COMPONENTS && h.width <= JPEG_SIDE_MAX));
    }
    memcpy(bad, PICTURE_420, sizeof bad);
    bad[4] = 0xff, bad[5] = 0xff; /* the first segment says it is 65535 bytes long */
    KTEST_CHECK(jpeg_header_parse(bad, sizeof bad, &h) == KERR_INVAL);
}

int main(void) {
    KTEST_RUN(test_a_picture_halved_both_ways);
    KTEST_RUN(test_other_samplings);
    KTEST_RUN(test_the_standard_tables);
    KTEST_RUN(test_hostile_bytes);
    return ktest_failures();
}
