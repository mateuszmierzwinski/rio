#include "core/parttable.h"

#include <stddef.h>

#include "core/errno.h"

#define MIB 1048576u
#define DOS_TABLE_AT 446u
#define DOS_ENTRY 16u
#define DOS_TYPE_LINUX 0x83u
#define DOS_TYPE_FAT32_LBA 0x0cu
#define DOS_TYPE_PROTECTIVE 0xeeu
#define DOS_SECTORS_MAX 0xffffffffull

#define GPT_ENTRIES 128u
#define GPT_ENTRY 128u
#define GPT_HEADER 92u
#define GPT_REVISION 0x00010000u

static uint8_t sector[4096];
/* The whole entry array, kept so its CRC is of what was written. */
static uint8_t entries[GPT_ENTRIES * GPT_ENTRY];

static void put16(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    put16(p, v);
    put16(p + 2, v >> 16);
}

static void put64(uint8_t *p, uint64_t v) {
    put32(p, (uint32_t)v);
    put32(p + 4, (uint32_t)(v >> 32));
}

static void fill(uint8_t *p, uint8_t v, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        p[i] = v;
    }
}

static void copy(uint8_t *to, const uint8_t *from, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        to[i] = from[i];
    }
}

/* CRC-32 as the UEFI specification asks (the IEEE polynomial, reflected):
 * bit by bit, because a table is sealed a few times in a disk's life. */
static uint32_t crc32_ieee(const uint8_t *p, uint32_t n) {
    uint32_t crc = 0xffffffffu;
    for (uint32_t i = 0; i < n; i++) {
        crc ^= p[i];
        for (uint32_t b = 0; b < 8u; b++) {
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static uint64_t mib_sectors(const struct blockdev *dev) {
    return MIB / dev->block_size;
}

static uint64_t gpt_array_sectors(const struct blockdev *dev) {
    return sizeof entries / dev->block_size;
}

/* The first sector a partition may start at and the last it may end at.
 * Partitions start on a mebibyte, as every tool has made them since disks
 * stopped having cylinders. False when the disk is too small for a table. */
static bool parttable_room(enum partition_table kind, const struct blockdev *dev, uint64_t *first,
                    uint64_t *last) {
    uint64_t end = dev->blocks;
    if (dev->block_size > sizeof sector || kind == PARTITION_TABLE_NONE) {
        return false;
    }
    if (kind == PARTITION_TABLE_GPT) {
        end = end > gpt_array_sectors(dev) + 1u ? end - gpt_array_sectors(dev) - 1u : 0;
    } else if (end > DOS_SECTORS_MAX) {
        end = DOS_SECTORS_MAX; /* a DOS table counts sectors in 32 bits */
    }
    *first = mib_sectors(dev);
    *last = end == 0 ? 0 : end - 1u;
    return *last > *first + mib_sectors(dev);
}

int parttable_whole(enum partition_table kind, const struct blockdev *dev, bool fat,
                    struct parttable *out) {
    uint64_t first, last;
    if (!parttable_room(kind, dev, &first, &last)) {
        return KERR_INVAL;
    }
    last = (last + 1u) / mib_sectors(dev) * mib_sectors(dev); /* ends on a mebibyte too */
    *out = (struct parttable){.kind = kind, .count = 1};
    out->part[0] = (struct partition){.first = first, .sectors = last - first, .present = true,
                                      .fat = fat};
    return KERR_OK;
}

/* Whether `t` can be written to `dev`: a kind, at most PARTITION_MAX
 * partitions, each inside the room, ascending and apart. */
static int parttable_check(const struct parttable *t, const struct blockdev *dev) {
    uint64_t first, last, free_from;
    if (t->count > PARTITION_MAX || !parttable_room(t->kind, dev, &first, &last)) {
        return KERR_INVAL;
    }
    free_from = first;
    for (uint32_t i = 0; i < t->count; i++) {
        const struct partition *p = &t->part[i];
        if (p->sectors == 0 || p->first < free_from || p->first > last ||
            p->sectors - 1u > last - p->first) {
            return KERR_INVAL;
        }
        free_from = p->first + p->sectors;
    }
    return KERR_OK;
}

static int put_sector(const struct blockdev *dev, uint64_t lba) {
    return dev->write(dev->self, lba, 1, sector);
}

/* One DOS entry. The cylinder fields say "past what they can name", as
 * every disk larger than 8 GiB has them. */
static void dos_entry(uint8_t *e, uint8_t type, uint64_t first, uint64_t sectors) {
    fill(e, 0, DOS_ENTRY);
    fill(e + 1u, 0xffu, 3);
    e[4] = type;
    fill(e + 5u, 0xffu, 3);
    put32(e + 8u, (uint32_t)first);
    put32(e + 12u, (uint32_t)(sectors > DOS_SECTORS_MAX ? DOS_SECTORS_MAX : sectors));
}

static int write_dos(const struct blockdev *dev, const struct parttable *t, const uint8_t *random) {
    fill(sector, 0, dev->block_size);
    copy(sector + 440u, random, 4); /* the disk signature */
    for (uint32_t i = 0; i < t->count; i++) {
        dos_entry(sector + DOS_TABLE_AT + i * DOS_ENTRY,
                  t->part[i].fat ? DOS_TYPE_FAT32_LBA : DOS_TYPE_LINUX, t->part[i].first,
                  t->part[i].sectors);
    }
    sector[510] = 0x55u;
    sector[511] = 0xaau;
    return put_sector(dev, 0);
}

/* A version 4 identity from random bytes, as RFC 4122 marks one. */
static void guid_from(uint8_t *out, const uint8_t *random) {
    copy(out, random, 16);
    out[7] = (uint8_t)((out[7] & 0x0fu) | 0x40u);
    out[8] = (uint8_t)((out[8] & 0x3fu) | 0x80u);
}

/* The two partition types written, as they lie on the disk: Linux
 * filesystem data, and Microsoft basic data (what FAT is given). */
static const uint8_t gpt_linux_data[16] = {0xaf, 0x3d, 0xc6, 0x0f, 0x83, 0x84, 0x72, 0x47,
                                           0x8e, 0x79, 0x3d, 0x69, 0xd8, 0x47, 0x7d, 0xe4};
static const uint8_t gpt_basic_data[16] = {0xa2, 0xa0, 0xd0, 0xeb, 0xe5, 0xb9, 0x33, 0x44,
                                           0x87, 0xc0, 0x68, 0xb6, 0xb7, 0x26, 0x99, 0xc7};

static void gpt_entries(const struct parttable *t, const uint8_t *random) {
    fill(entries, 0, sizeof entries);
    for (uint32_t i = 0; i < t->count; i++) {
        uint8_t *e = entries + i * GPT_ENTRY;
        copy(e, t->part[i].fat ? gpt_basic_data : gpt_linux_data, 16);
        guid_from(e + 16u, random + 16u * (i + 1u));
        put64(e + 32u, t->part[i].first);
        put64(e + 40u, t->part[i].first + t->part[i].sectors - 1u);
    }
}

/* One of the two headers: `self` where it lies, `other` where its twin
 * does, `array` where its copy of the entries starts. */
static int gpt_header(const struct blockdev *dev, const uint8_t *random, uint64_t self,
                      uint64_t other, uint64_t array) {
    fill(sector, 0, dev->block_size);
    copy(sector, (const uint8_t *)"EFI PART", 8);
    put32(sector + 8u, GPT_REVISION);
    put32(sector + 12u, GPT_HEADER);
    put64(sector + 24u, self);
    put64(sector + 32u, other);
    put64(sector + 40u, 2u + gpt_array_sectors(dev));
    put64(sector + 48u, dev->blocks - gpt_array_sectors(dev) - 2u);
    guid_from(sector + 56u, random);
    put64(sector + 72u, array);
    put32(sector + 80u, GPT_ENTRIES);
    put32(sector + 84u, GPT_ENTRY);
    put32(sector + 88u, crc32_ieee(entries, sizeof entries));
    put32(sector + 16u, crc32_ieee(sector, GPT_HEADER));
    return put_sector(dev, self);
}

static int gpt_copy(const struct blockdev *dev, const uint8_t *random, uint64_t self,
                    uint64_t other, uint64_t array) {
    int rc = dev->write(dev->self, array, (uint32_t)gpt_array_sectors(dev), entries);
    return rc != KERR_OK ? rc : gpt_header(dev, random, self, other, array);
}

/* The DOS table in front of a GPT: one entry of type EE over the disk. */
static int protective(const struct blockdev *dev) {
    fill(sector, 0, dev->block_size);
    dos_entry(sector + DOS_TABLE_AT, DOS_TYPE_PROTECTIVE, 1, dev->blocks - 1u);
    fill(sector + DOS_TABLE_AT + 1u, 0, 3);
    sector[DOS_TABLE_AT + 2u] = 0x02u; /* starts at sector 1, in the old notation */
    sector[510] = 0x55u;
    sector[511] = 0xaau;
    return put_sector(dev, 0);
}

static int write_gpt(const struct blockdev *dev, const struct parttable *t, const uint8_t *random) {
    uint64_t last = dev->blocks - 1u;
    int rc;
    gpt_entries(t, random);
    rc = gpt_copy(dev, random, last, 1, last - gpt_array_sectors(dev));
    if (rc == KERR_OK) {
        rc = gpt_copy(dev, random, 1, last, 2);
    }
    return rc != KERR_OK ? rc : protective(dev);
}

int parttable_write(const struct blockdev *dev, const struct parttable *t, const uint8_t *random) {
    int rc = parttable_check(t, dev);
    if (rc != KERR_OK || dev->write == NULL || dev->read_only) {
        return rc != KERR_OK ? rc : KERR_ROFS;
    }
    if (t->kind == PARTITION_TABLE_GPT) {
        rc = write_gpt(dev, t, random);
    } else {
        rc = parttable_clear(dev); /* a GPT left behind would be read first */
        rc = rc != KERR_OK ? rc : write_dos(dev, t, random);
    }
    return rc != KERR_OK || dev->flush == NULL ? rc : dev->flush(dev->self);
}

int parttable_clear(const struct blockdev *dev) {
    int rc;
    if (dev->write == NULL || dev->read_only || dev->block_size > sizeof sector ||
        dev->blocks < 3u) {
        return dev->blocks < 3u ? KERR_INVAL : KERR_ROFS;
    }
    fill(sector, 0, dev->block_size);
    rc = put_sector(dev, dev->blocks - 1u);
    rc = rc != KERR_OK ? rc : put_sector(dev, 1);
    return rc != KERR_OK ? rc : put_sector(dev, 0);
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t get64(const uint8_t *p) {
    return (uint64_t)get32(p) | ((uint64_t)get32(p + 4) << 32);
}

/* The DOS entry that starts at `first` given the type its contents ask
 * for. KERR_NOENT when sector 0 names no such partition. */
static int dos_set_fat(const struct blockdev *dev, uint64_t first, bool fat) {
    int rc = dev->read(dev->self, 0, 1, sector);
    for (uint32_t i = 0; rc == KERR_OK && i < 4u; i++) {
        uint8_t *e = sector + DOS_TABLE_AT + i * DOS_ENTRY;
        if (e[4] != 0 && e[4] != DOS_TYPE_PROTECTIVE && get32(e + 8u) == first) {
            e[4] = fat ? DOS_TYPE_FAT32_LBA : DOS_TYPE_LINUX;
            return put_sector(dev, 0);
        }
    }
    return rc != KERR_OK ? rc : KERR_NOENT;
}

/* One GPT copy (its header at `header`) with the entry that starts at
 * `first` retyped, the array and the header sealed again. Only a table of
 * the shape this file writes is touched: 128 entries of 128 bytes. */
static int gpt_set_fat(const struct blockdev *dev, uint64_t header, uint64_t first, bool fat) {
    uint64_t array;
    int rc = dev->read(dev->self, header, 1, sector);
    if (rc != KERR_OK || get32(sector + 80u) != GPT_ENTRIES || get32(sector + 84u) != GPT_ENTRY) {
        return rc != KERR_OK ? rc : KERR_NOSYS;
    }
    array = get64(sector + 72u);
    rc = dev->read(dev->self, array, (uint32_t)gpt_array_sectors(dev), entries);
    for (uint32_t i = 0; rc == KERR_OK && i < GPT_ENTRIES; i++) {
        uint8_t *e = entries + i * GPT_ENTRY;
        if (get64(e + 32u) == first && get64(e + 40u) >= first && get64(e + 40u) != 0) {
            copy(e, fat ? gpt_basic_data : gpt_linux_data, 16);
            put32(sector + 88u, crc32_ieee(entries, sizeof entries));
            put32(sector + 16u, 0);
            put32(sector + 16u, crc32_ieee(sector, GPT_HEADER));
            rc = dev->write(dev->self, array, (uint32_t)gpt_array_sectors(dev), entries);
            return rc != KERR_OK ? rc : put_sector(dev, header);
        }
    }
    return rc != KERR_OK ? rc : KERR_NOENT;
}

int parttable_set_fat(const struct blockdev *dev, uint64_t first, bool fat) {
    int rc;
    if (dev->write == NULL || dev->read_only || dev->block_size > sizeof sector) {
        return KERR_ROFS;
    }
    rc = dev->read(dev->self, 1, 1, sector);
    if (rc != KERR_OK) {
        return rc;
    }
    if (get64(sector) != 0x5452415020494645ull) { /* "EFI PART" */
        return dos_set_fat(dev, first, fat);
    }
    rc = gpt_set_fat(dev, dev->blocks - 1u, first, fat);
    return rc != KERR_OK ? rc : gpt_set_fat(dev, 1, first, fat);
}
