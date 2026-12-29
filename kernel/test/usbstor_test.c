#include "core/usbstor.h"

#include <string.h>

#include "ktest.h"

static void test_a_read_in_its_wrapper(void) {
    struct usbstor_command c = usbstor_read(0x01020304ull, 8, 512);
    uint8_t cbw[USBSTOR_CBW_BYTES];
    static const uint8_t want[USBSTOR_CBW_BYTES] = {
        'U', 'S', 'B', 'C', 0x78, 0x56, 0x34, 0x12, /* the signature, the tag */
        0x00, 0x10, 0x00, 0x00, 0x80, 0x00, 10,     /* 4096 bytes, in, unit 0, a 10-byte command */
        0x28, 0, 0x01, 0x02, 0x03, 0x04, 0, 0x00, 0x08, 0, /* READ(10): the address and the count, big-endian */
    };
    KTEST_CHECK(c.cdb_bytes == 10u && c.data_bytes == 4096u && c.data_in);
    usbstor_cbw(cbw, 0x12345678u, 0, &c);
    KTEST_CHECK(memcmp(cbw, want, sizeof want) == 0);
}

static void test_a_write_past_32_bits_is_the_long_form(void) {
    struct usbstor_command c = usbstor_write(0x0000000500000001ull, 0x0102, 4096);
    uint8_t cbw[USBSTOR_CBW_BYTES];
    KTEST_CHECK(c.cdb_bytes == 16u && !c.data_in && c.data_bytes == 0x0102u * 4096u && c.cdb[0] == 0x8a);
    KTEST_CHECK(c.cdb[5] == 0x05 && c.cdb[9] == 0x01 && c.cdb[12] == 0x01 && c.cdb[13] == 0x02);
    usbstor_cbw(cbw, 1, 3, &c);
    KTEST_CHECK(cbw[12] == 0u && cbw[13] == 3u && cbw[14] == 16u && cbw[15] == 0x8a);
    c = usbstor_write(7, 1, 512);
    KTEST_CHECK(c.cdb_bytes == 10u && c.cdb[0] == 0x2a && c.cdb[5] == 7 && c.cdb[8] == 1);
}

static void test_the_small_commands(void) {
    struct usbstor_command c = usbstor_inquiry();
    KTEST_CHECK(c.cdb[0] == 0x12 && c.cdb[4] == 36 && c.data_bytes == 36u && c.data_in && c.cdb_bytes == 6u);
    c = usbstor_test_unit_ready();
    KTEST_CHECK(c.cdb[0] == 0x00 && c.data_bytes == 0u && c.cdb_bytes == 6u);
    c = usbstor_request_sense();
    KTEST_CHECK(c.cdb[0] == 0x03 && c.cdb[4] == 18 && c.data_bytes == 18u);
    c = usbstor_read_capacity10();
    KTEST_CHECK(c.cdb[0] == 0x25 && c.data_bytes == 8u && c.cdb_bytes == 10u);
    c = usbstor_read_capacity16();
    KTEST_CHECK(c.cdb[0] == 0x9e && c.cdb[1] == 0x10 && c.cdb[13] == 32 && c.data_bytes == 32u && c.cdb_bytes == 16u);
    c = usbstor_synchronize_cache();
    KTEST_CHECK(c.cdb[0] == 0x35 && c.data_bytes == 0u);
}

static void test_a_status_is_checked_whole(void) {
    uint8_t csw[USBSTOR_CSW_BYTES] = {'U', 'S', 'B', 'S', 0x78, 0x56, 0x34, 0x12, 0x00, 0x02, 0, 0, 0};
    uint32_t residue = 7;
    KTEST_CHECK(usbstor_csw(csw, sizeof csw, 0x12345678u, &residue) == USBSTOR_PASSED && residue == 512u);
    csw[12] = 1;
    KTEST_CHECK(usbstor_csw(csw, sizeof csw, 0x12345678u, &residue) == USBSTOR_FAILED);
    csw[12] = 2;
    KTEST_CHECK(usbstor_csw(csw, sizeof csw, 0x12345678u, &residue) == USBSTOR_PHASE_ERROR);
    csw[12] = 3;
    KTEST_CHECK(usbstor_csw(csw, sizeof csw, 0x12345678u, &residue) == USBSTOR_NOT_A_STATUS);
    csw[12] = 0;
    KTEST_CHECK(usbstor_csw(csw, sizeof csw, 0x12345679u, &residue) == USBSTOR_NOT_A_STATUS); /* another command's */
    KTEST_CHECK(usbstor_csw(csw, 12, 0x12345678u, &residue) == USBSTOR_NOT_A_STATUS);
    KTEST_CHECK(usbstor_csw(csw, 14, 0x12345678u, &residue) == USBSTOR_NOT_A_STATUS);
    KTEST_CHECK(usbstor_csw(NULL, 13, 0x12345678u, &residue) == USBSTOR_NOT_A_STATUS);
    csw[0] = 'X';
    KTEST_CHECK(usbstor_csw(csw, sizeof csw, 0x12345678u, &residue) == USBSTOR_NOT_A_STATUS);
}

static void test_capacities(void) {
    uint8_t ten[8] = {0x00, 0xee, 0x7f, 0xff, 0, 0, 0x02, 0x00}; /* 15,630,336 blocks of 512: an 8 GB stick */
    uint8_t sixteen[32] = {0, 0, 0, 1, 0, 0, 0, 0xff, 0, 0, 0x10, 0x00};
    uint64_t blocks = 0;
    uint32_t block_bytes = 0;
    bool needs16 = true;
    KTEST_CHECK(usbstor_capacity10(ten, &blocks, &block_bytes, &needs16) && !needs16);
    KTEST_CHECK(blocks == 0x00ee8000ull && block_bytes == 512u);
    memset(ten, 0xff, 4);
    KTEST_CHECK(!usbstor_capacity10(ten, &blocks, &block_bytes, &needs16) && needs16);
    ten[0] = 0, ten[6] = 0x03; /* a block of 768 bytes: no disk has one */
    KTEST_CHECK(!usbstor_capacity10(ten, &blocks, &block_bytes, &needs16) && !needs16);
    KTEST_CHECK(usbstor_capacity16(sixteen, &blocks, &block_bytes) && blocks == 0x100000100ull && block_bytes == 4096u);
    memset(sixteen, 0xff, 8);
    KTEST_CHECK(!usbstor_capacity16(sixteen, &blocks, &block_bytes));
    sixteen[0] = 0x7f; /* more bytes than 2^63 */
    KTEST_CHECK(!usbstor_capacity16(sixteen, &blocks, &block_bytes));
}

static void test_sense_and_identity(void) {
    uint8_t sense[18] = {0x70, 0, 0x06, 0, 0, 0, 0, 10, 0, 0, 0, 0, 0x28, 0x00};
    uint8_t inquiry[36] = {0, 0x80, 4, 2, 31, 0, 0, 0, 'I', 'm', 'a', 't', 'i', 'o', 'n', ' ',
                           'N', 'a', 'n', 'o', ' ', 'P', 'r', 'o', 0x01, ' ', ' ', ' ', ' ', ' ', ' ', ' ', '1', '.', '0', '0'};
    uint8_t key = 0, code = 0, qualifier = 9;
    char maker[9], product[17];
    bool removable = false;
    KTEST_CHECK(usbstor_sense(sense, sizeof sense, &key, &code, &qualifier) && key == 6 && code == 0x28 && qualifier == 0);
    KTEST_CHECK(!usbstor_sense(sense, 13, &key, &code, &qualifier) && !usbstor_sense(NULL, 18, &key, &code, &qualifier));
    sense[0] = 0x72; /* descriptor format: not read here */
    KTEST_CHECK(!usbstor_sense(sense, sizeof sense, &key, &code, &qualifier));
    KTEST_CHECK(usbstor_identity(inquiry, sizeof inquiry, maker, product, &removable) && removable);
    KTEST_CHECK(strcmp(maker, "Imation") == 0 && strcmp(product, "Nano Pro?") == 0);
    KTEST_CHECK(!usbstor_identity(inquiry, 35, maker, product, &removable));
    memset(inquiry + 8, ' ', 24);
    KTEST_CHECK(usbstor_identity(inquiry, sizeof inquiry, maker, product, &removable) && maker[0] == '\0' && product[0] == '\0');
}

int main(void) {
    KTEST_RUN(test_a_read_in_its_wrapper);
    KTEST_RUN(test_a_status_is_checked_whole);
    KTEST_RUN(test_a_write_past_32_bits_is_the_long_form);
    KTEST_RUN(test_capacities);
    KTEST_RUN(test_sense_and_identity);
    KTEST_RUN(test_the_small_commands);
    return ktest_failures();
}
