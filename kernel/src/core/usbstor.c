#include "core/usbstor.h"

#include <stddef.h>

#define CBW_SIGNATURE 0x43425355u /* "USBC" */
#define CSW_SIGNATURE 0x53425355u /* "USBS" */

static void put_le32(uint8_t *at, uint32_t v) {
    at[0] = (uint8_t)v, at[1] = (uint8_t)(v >> 8), at[2] = (uint8_t)(v >> 16), at[3] = (uint8_t)(v >> 24);
}

static uint32_t le32(const uint8_t *at) {
    return (uint32_t)at[0] | ((uint32_t)at[1] << 8) | ((uint32_t)at[2] << 16) | ((uint32_t)at[3] << 24);
}

static void put_be32(uint8_t *at, uint32_t v) {
    at[0] = (uint8_t)(v >> 24), at[1] = (uint8_t)(v >> 16), at[2] = (uint8_t)(v >> 8), at[3] = (uint8_t)v;
}

static uint32_t be32(const uint8_t *at) {
    return ((uint32_t)at[0] << 24) | ((uint32_t)at[1] << 16) | ((uint32_t)at[2] << 8) | (uint32_t)at[3];
}

static uint64_t be64(const uint8_t *at) {
    return ((uint64_t)be32(at) << 32) | be32(at + 4);
}

/* A command of `bytes` SCSI bytes whose first is `op`, with `data` bytes of data coming in. */
static struct usbstor_command a_command(uint8_t op, uint8_t bytes, uint32_t data) {
    struct usbstor_command c = {.cdb = {op}, .cdb_bytes = bytes, .data_bytes = data, .data_in = true};
    return c;
}

struct usbstor_command usbstor_inquiry(void) {
    struct usbstor_command c = a_command(0x12, 6, 36);
    c.cdb[4] = 36;
    return c;
}

struct usbstor_command usbstor_test_unit_ready(void) {
    return a_command(0x00, 6, 0);
}

struct usbstor_command usbstor_request_sense(void) {
    struct usbstor_command c = a_command(0x03, 6, 18);
    c.cdb[4] = 18;
    return c;
}

struct usbstor_command usbstor_read_capacity10(void) {
    return a_command(0x25, 10, 8);
}

struct usbstor_command usbstor_read_capacity16(void) {
    struct usbstor_command c = a_command(0x9e, 16, 32);
    c.cdb[1] = 0x10; /* the service action: READ CAPACITY (16) */
    c.cdb[13] = 32;
    return c;
}

struct usbstor_command usbstor_synchronize_cache(void) {
    return a_command(0x35, 10, 0);
}

/* A read or a write: the 10-byte form, or the 16-byte one for an address past 32 bits. */
static struct usbstor_command transfer(uint8_t op10, uint8_t op16, uint64_t lba, uint32_t blocks, uint32_t block_bytes) {
    struct usbstor_command c = a_command(lba > 0xffffffffull ? op16 : op10, lba > 0xffffffffull ? 16 : 10,
                                         blocks * block_bytes);
    if (lba > 0xffffffffull) {
        put_be32(c.cdb + 2, (uint32_t)(lba >> 32));
        put_be32(c.cdb + 6, (uint32_t)lba);
        put_be32(c.cdb + 10, blocks);
    } else {
        put_be32(c.cdb + 2, (uint32_t)lba);
        c.cdb[7] = (uint8_t)(blocks >> 8), c.cdb[8] = (uint8_t)blocks;
    }
    return c;
}

struct usbstor_command usbstor_read(uint64_t lba, uint32_t blocks, uint32_t block_bytes) {
    return transfer(0x28, 0x88, lba, blocks, block_bytes);
}

struct usbstor_command usbstor_write(uint64_t lba, uint32_t blocks, uint32_t block_bytes) {
    struct usbstor_command c = transfer(0x2a, 0x8a, lba, blocks, block_bytes);
    c.data_in = false;
    return c;
}

void usbstor_cbw(uint8_t out[USBSTOR_CBW_BYTES], uint32_t tag, uint8_t lun, const struct usbstor_command *c) {
    uint8_t bytes = c->cdb_bytes > 16u ? 16u : c->cdb_bytes;
    for (uint32_t i = 0; i < USBSTOR_CBW_BYTES; i++) {
        out[i] = 0;
    }
    put_le32(out, CBW_SIGNATURE);
    put_le32(out + 4, tag);
    put_le32(out + 8, c->data_bytes);
    out[12] = c->data_in ? 0x80u : 0u;
    out[13] = lun & 0x0fu;
    out[14] = bytes;
    for (uint32_t i = 0; i < bytes; i++) {
        out[15u + i] = c->cdb[i];
    }
}

enum usbstor_status usbstor_csw(const uint8_t *in, uint32_t bytes, uint32_t tag, uint32_t *residue) {
    if (in == NULL || bytes != USBSTOR_CSW_BYTES || le32(in) != CSW_SIGNATURE || le32(in + 4) != tag) {
        return USBSTOR_NOT_A_STATUS;
    }
    *residue = le32(in + 8);
    switch (in[12]) {
    case 0: return USBSTOR_PASSED;
    case 1: return USBSTOR_FAILED;
    case 2: return USBSTOR_PHASE_ERROR;
    default: return USBSTOR_NOT_A_STATUS;
    }
}

/* Whether a disk can be `blocks` blocks of `block_bytes`: a size a disk has, and one that fits. */
static bool a_disk_can_be(uint64_t blocks, uint32_t block_bytes) {
    bool a_size = block_bytes == 512u || block_bytes == 1024u || block_bytes == 2048u || block_bytes == 4096u;
    return a_size && blocks != 0 && blocks <= (1ull << 63) / block_bytes;
}

bool usbstor_capacity10(const uint8_t in[8], uint64_t *blocks, uint32_t *block_bytes, bool *needs16) {
    uint32_t last = be32(in);
    *needs16 = last == 0xffffffffu;
    if (*needs16 || !a_disk_can_be((uint64_t)last + 1u, be32(in + 4))) {
        return false;
    }
    *blocks = (uint64_t)last + 1u;
    *block_bytes = be32(in + 4);
    return true;
}

bool usbstor_capacity16(const uint8_t in[32], uint64_t *blocks, uint32_t *block_bytes) {
    uint64_t last = be64(in);
    if (last == UINT64_MAX || !a_disk_can_be(last + 1u, be32(in + 8))) {
        return false;
    }
    *blocks = last + 1u;
    *block_bytes = be32(in + 8);
    return true;
}

bool usbstor_sense(const uint8_t *in, uint32_t bytes, uint8_t *key, uint8_t *code, uint8_t *qualifier) {
    if (in == NULL || bytes < 14u || ((in[0] & 0x7fu) != 0x70u && (in[0] & 0x7fu) != 0x71u)) {
        return false;
    }
    *key = in[2] & 0x0fu;
    *code = in[12];
    *qualifier = in[13];
    return true;
}

/* `bytes` bytes of the device's as text: what is not printable made '?', the
 * blanks at the end cut. A field with nothing printable in it (an adapter
 * that fills its product with zeros, as a Sabrent one does) is no text. */
static void text_of(char *to, const uint8_t *from, uint32_t bytes) {
    uint32_t end = 0, printable = 0;
    for (uint32_t i = 0; i < bytes; i++) {
        bool ok = from[i] >= 0x20u && from[i] < 0x7fu;
        to[i] = ok ? (char)from[i] : '?';
        end = to[i] != ' ' ? i + 1u : end;
        printable += ok && from[i] != ' ' ? 1u : 0u;
    }
    to[printable != 0 ? end : 0] = '\0';
}

bool usbstor_identity(const uint8_t *in, uint32_t bytes, char maker[9], char product[17], bool *removable) {
    if (in == NULL || bytes < 36u) {
        return false;
    }
    *removable = (in[1] & 0x80u) != 0;
    text_of(maker, in + 8, 8);
    text_of(product, in + 16, 16);
    return true;
}
