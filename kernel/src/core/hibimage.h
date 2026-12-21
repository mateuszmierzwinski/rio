/* hibimage — the hibernation image's format, and every check a boot makes
 * before it believes one (plan S1.2, docs/power/hibernate-plan.md §2).
 *
 * Pure, so it is host-tested and fuzzed: **an image is untrusted input until
 * checked.** Anyone who could write `/hibernate` could otherwise have the
 * next boot copy pages anywhere in memory. Every field is read byte by byte
 * as little-endian and every size is computed with overflow checked, so any
 * bytes at all give a verdict, never a read outside what was given.
 *
 * The file, in 4 KiB pages:
 *
 *   header      one page, written last, its CRC-32C in its last four bytes
 *   frames      the physical frame number of each saved page, ascending,
 *               eight bytes each (`frames_offset`)
 *   crcs        a CRC-32C for each chunk of `chunk_pages` pages (`crcs_offset`)
 *   pages       the saved pages, in the order of the frame table
 *               (`pages_offset`)
 *
 * A header whose magic is all zeroes is no image: that is how one is
 * forgotten after a restore or a refusal.
 */
#ifndef MINIKERN_CORE_HIBIMAGE_H
#define MINIKERN_CORE_HIBIMAGE_H

#include <stdbool.h>
#include <stdint.h>

#define HIB_PAGE_BYTES 4096u
#define HIB_HEADER_BYTES HIB_PAGE_BYTES
#define HIB_VERSION 1u
#define HIB_BUILD_ID_BYTES 32u
#define HIB_UUID_BYTES 16u

/* What the header says. */
struct hib_header {
    uint32_t version;
    uint8_t build_id[HIB_BUILD_ID_BYTES]; /* which kernel wrote it */
    uint8_t volume_uuid[HIB_UUID_BYTES];  /* the root volume it was made over */
    uint64_t volume_log;                  /* that volume's log position then */
    uint64_t ram_base;
    uint64_t ram_bytes;
    uint64_t pages;
    uint32_t chunk_pages;
    uint32_t chunks;
    uint64_t frames_offset;
    uint64_t crcs_offset;
    uint64_t pages_offset;
    uint64_t restore_frame;   /* the trampoline's page: free in the saved kernel */
    uint64_t snapshot_ns;     /* the saved kernel's clock at the snapshot */
    uint64_t resume_cookie;   /* the saved kernel's, opaque here */
    uint64_t snapshot_hart;   /* the hart that saved its context: the one to restore on */
    uint64_t kernel_satp;     /* the saved kernel's page-table root, as `satp` takes it */
    uint32_t frames_crc;      /* of the frame table */
    uint32_t crcs_crc;        /* of the CRC table */
};

/* What the booting kernel knows, to hold an image against. */
struct hib_expect {
    uint8_t build_id[HIB_BUILD_ID_BYTES];
    uint8_t volume_uuid[HIB_UUID_BYTES];
    uint64_t volume_log;
    uint64_t ram_base;
    uint64_t ram_bytes;
    uint64_t firmware_end; /* frames below this address are the firmware's */
    uint64_t file_bytes;
};

enum hib_verdict {
    HIB_OK,
    HIB_NONE,          /* no image: the magic is zero */
    HIB_BAD_MAGIC,
    HIB_BAD_CRC,       /* of the header */
    HIB_BAD_VERSION,
    HIB_BAD_LAYOUT,    /* sizes or offsets that do not make a file */
    HIB_TRUNCATED,     /* the layout needs more than the file has */
    HIB_OTHER_BUILD,   /* written by another kernel */
    HIB_OTHER_MEMORY,  /* made on a machine with other RAM */
    HIB_OTHER_VOLUME,  /* made over another root volume */
    HIB_STALE,         /* the volume was written since */
    HIB_BAD_RESTORE,   /* the trampoline's page outside RAM or over firmware */
    HIB_BAD_FRAMES,    /* a frame out of order, outside RAM, over firmware, or the trampoline's */
    HIB_BAD_TABLE,     /* a table's CRC */
    HIB_BAD_CHUNK,     /* a chunk of pages' CRC */
};

/* A word for the log: "written by another kernel" and so on. */
const char *hib_verdict_name(enum hib_verdict v);

/* The header as bytes, its CRC set: what is written last. */
void hib_header_encode(const struct hib_header *h, uint8_t out[HIB_HEADER_BYTES]);

/* The header's fields, read without judging them. */
void hib_header_decode(const uint8_t in[HIB_HEADER_BYTES], struct hib_header *out);

/* Every check of the header against what the boot knows, in this order:
 * magic, CRC, version, layout, size, build, memory, volume, log position,
 * restore page. The first that fails is the verdict. */
enum hib_verdict hib_header_check(const uint8_t in[HIB_HEADER_BYTES], const struct hib_expect *want,
                                  struct hib_header *out);

/* The layout for `pages` pages in chunks of `chunk_pages`: the offsets and
 * the chunk count, and the file size it needs. false when it cannot be
 * expressed (zero chunk size, or sizes that overflow). */
bool hib_layout(uint64_t pages, uint32_t chunk_pages, struct hib_header *h, uint64_t *file_bytes);

/* The frame table (`bytes` of it, as read at `frames_offset`), against the
 * header: its CRC, then each frame in RAM, above the firmware, not the
 * trampoline's page, strictly ascending. */
enum hib_verdict hib_frames_check(const uint8_t *table, uint64_t bytes, const struct hib_header *h,
                                  const struct hib_expect *want);

/* The CRC table's own CRC. */
enum hib_verdict hib_crcs_check(const uint8_t *table, uint64_t bytes, const struct hib_header *h);

/* Frame `i` of a checked table. */
uint64_t hib_frame(const uint8_t *table, uint64_t i);

/* Chunk `i`'s pages (`bytes` of them) against its CRC in a checked table;
 * `i` must be below the header's `chunks`. */
enum hib_verdict hib_chunk_check(const uint8_t *crcs, uint32_t i, const void *pages, uint64_t bytes);

/* The CRC-32C to store for a chunk of pages. */
uint32_t hib_chunk_crc(const void *pages, uint64_t bytes);

#endif
