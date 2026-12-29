/* usbstor — USB mass storage as bytes: the Bulk-Only Transport's two wrappers
 * and the SCSI commands a disk needs (plan K10.1).
 *
 * A command goes to the device as a 31-byte wrapper (CBW) on its bulk OUT
 * endpoint, its data follows in either direction, and the device answers
 * with a 13-byte status wrapper (CSW) on bulk IN. Inside the wrapper is a
 * SCSI command: INQUIRY, TEST UNIT READY, READ CAPACITY, READ, WRITE,
 * SYNCHRONIZE CACHE, REQUEST SENSE. Numbers in the wrappers are
 * little-endian and those in SCSI big-endian, which is the usual place to
 * go wrong.
 *
 * Every byte that comes back is the device's, and a device can be anything
 * plugged in: a status wrapper is checked whole (its length, its signature,
 * its tag) before it is believed, and a capacity that makes no sense is
 * refused (test/cve/usbstor_cve_test.c). Pure. */
#ifndef MINIKERN_CORE_USBSTOR_H
#define MINIKERN_CORE_USBSTOR_H

#include <stdbool.h>
#include <stdint.h>

#define USBSTOR_CBW_BYTES 31u
#define USBSTOR_CSW_BYTES 13u

/* One command: its SCSI bytes, how much data goes with it and which way. */
struct usbstor_command {
    uint8_t cdb[16];
    uint8_t cdb_bytes;
    uint32_t data_bytes;
    bool data_in; /* the device sends the data */
};

struct usbstor_command usbstor_inquiry(void);            /* 36 bytes in */
struct usbstor_command usbstor_test_unit_ready(void);    /* no data */
struct usbstor_command usbstor_request_sense(void);      /* 18 bytes in */
struct usbstor_command usbstor_read_capacity10(void);    /* 8 bytes in */
struct usbstor_command usbstor_read_capacity16(void);    /* 32 bytes in */
struct usbstor_command usbstor_synchronize_cache(void);  /* no data */
/* READ(10) and WRITE(10) of `blocks` blocks of `block_bytes` from `lba`; (16)
 * when the address does not fit 32 bits. `blocks` is 1 to 65535. */
struct usbstor_command usbstor_read(uint64_t lba, uint32_t blocks, uint32_t block_bytes);
struct usbstor_command usbstor_write(uint64_t lba, uint32_t blocks, uint32_t block_bytes);

/* The command's wrapper for logical unit `lun`, numbered `tag`. */
void usbstor_cbw(uint8_t out[USBSTOR_CBW_BYTES], uint32_t tag, uint8_t lun, const struct usbstor_command *c);

enum usbstor_status {
    USBSTOR_PASSED,      /* done */
    USBSTOR_FAILED,      /* the command failed: REQUEST SENSE says why */
    USBSTOR_PHASE_ERROR, /* the device lost its place: it must be reset */
    USBSTOR_NOT_A_STATUS, /* not a status wrapper, or not this command's */
};

/* What a status wrapper of `bytes` bytes says of command `tag`; `residue` is
 * how much of the data did not go. */
enum usbstor_status usbstor_csw(const uint8_t *in, uint32_t bytes, uint32_t tag, uint32_t *residue);

/* READ CAPACITY's answers: how many blocks and how big. False for an answer
 * no disk gives (a block that is not 512, 1024, 2048 or 4096 bytes; no
 * blocks; a size past 2^63 bytes). `needs16` (the 10-byte form only): the
 * disk has more blocks than fit, and the 16-byte form must be asked. */
bool usbstor_capacity10(const uint8_t in[8], uint64_t *blocks, uint32_t *block_bytes, bool *needs16);
bool usbstor_capacity16(const uint8_t in[32], uint64_t *blocks, uint32_t *block_bytes);

/* REQUEST SENSE's answer: the key, the code and its qualifier. False when it
 * is not fixed-format sense data of at least 14 bytes. */
bool usbstor_sense(const uint8_t *in, uint32_t bytes, uint8_t *key, uint8_t *code, uint8_t *qualifier);

/* INQUIRY's answer: the maker and the product as text (the padding cut, what
 * is not printable made '?'), and whether the medium is removable. `maker`
 * holds 9 bytes, `product` 17. False for fewer than 36 bytes. */
bool usbstor_identity(const uint8_t *in, uint32_t bytes, char maker[9], char product[17], bool *removable);

#endif
