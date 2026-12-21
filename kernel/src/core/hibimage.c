#include "core/hibimage.h"

#include <stddef.h>

#include "lib/crc32c.h"

/* Where each field lies in the header page. */
#define AT_MAGIC 0u
#define AT_VERSION 8u
#define AT_BUILD_ID 16u
#define AT_UUID 48u
#define AT_VOLUME_LOG 64u
#define AT_RAM_BASE 72u
#define AT_RAM_BYTES 80u
#define AT_PAGES 88u
#define AT_CHUNK_PAGES 96u
#define AT_CHUNKS 100u
#define AT_FRAMES 104u
#define AT_CRCS 112u
#define AT_PAGES_AT 120u
#define AT_RESTORE 128u
#define AT_SNAPSHOT 136u
#define AT_COOKIE 144u
#define AT_FRAMES_CRC 152u
#define AT_CRCS_CRC 156u
#define AT_HART 160u
#define AT_SATP 168u
#define AT_FIELDS_END 176u
#define AT_HEADER_CRC (HIB_HEADER_BYTES - 4u)

#define MAX_CHUNK_PAGES 65536u /* 256 MiB a chunk: its CRC is one 32-bit length */

static const uint8_t magic[8] = {'R', 'I', 'O', '-', 'H', 'I', 'B', '1'};

/* ── bytes ─────────────────────────────────────────────────────────────── */

static uint64_t get(const uint8_t *p, uint32_t bytes) {
    uint64_t v = 0;
    for (uint32_t i = bytes; i > 0u; i--) {
        v = v << 8 | p[i - 1u];
    }
    return v;
}

static void set(uint8_t *p, uint32_t bytes, uint64_t v) {
    for (uint32_t i = 0; i < bytes; i++, v >>= 8) {
        p[i] = (uint8_t)v;
    }
}

static void copy(uint8_t *to, const uint8_t *from, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        to[i] = from[i];
    }
}

static bool same(const uint8_t *a, const uint8_t *b, uint32_t n) {
    uint8_t diff = 0;
    for (uint32_t i = 0; i < n; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0u;
}

static bool all_zero(const uint8_t *p, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        if (p[i] != 0u) {
            return false;
        }
    }
    return true;
}

/* CRC-32C of any length, folded in pieces a 32-bit length can say. */
static uint32_t crc_of(const void *data, uint64_t bytes) {
    const uint8_t *p = data;
    uint32_t crc = CRC32C_SEED;
    while (bytes > 0u) {
        uint32_t piece = bytes > 0x40000000u ? 0x40000000u : (uint32_t)bytes;
        crc = crc32c_update(crc, p, piece);
        p += piece;
        bytes -= piece;
    }
    return ~crc;
}

/* ── names ─────────────────────────────────────────────────────────────── */

const char *hib_verdict_name(enum hib_verdict v) {
    static const char *const names[] = {
        "a good image", "no image", "not an image", "a header that fails its CRC",
        "another version", "sizes that do not make a file", "a truncated file",
        "written by another kernel", "made with other memory", "made over another root volume",
        "the volume was written since", "a trampoline page outside usable memory",
        "a bad frame table", "a table that fails its CRC", "a chunk of pages that fails its CRC",
    };
    return (uint32_t)v < sizeof names / sizeof names[0] ? names[v] : "an unknown verdict";
}

/* ── encoding ──────────────────────────────────────────────────────────── */

static void encode_sizes(const struct hib_header *h, uint8_t *out) {
    set(out + AT_VOLUME_LOG, 8, h->volume_log);
    set(out + AT_RAM_BASE, 8, h->ram_base);
    set(out + AT_RAM_BYTES, 8, h->ram_bytes);
    set(out + AT_PAGES, 8, h->pages);
    set(out + AT_CHUNK_PAGES, 4, h->chunk_pages);
    set(out + AT_CHUNKS, 4, h->chunks);
    set(out + AT_FRAMES, 8, h->frames_offset);
    set(out + AT_CRCS, 8, h->crcs_offset);
    set(out + AT_PAGES_AT, 8, h->pages_offset);
    set(out + AT_RESTORE, 8, h->restore_frame);
    set(out + AT_SNAPSHOT, 8, h->snapshot_ns);
    set(out + AT_COOKIE, 8, h->resume_cookie);
    set(out + AT_FRAMES_CRC, 4, h->frames_crc);
    set(out + AT_CRCS_CRC, 4, h->crcs_crc);
    set(out + AT_HART, 8, h->snapshot_hart);
    set(out + AT_SATP, 8, h->kernel_satp);
}

void hib_header_encode(const struct hib_header *h, uint8_t out[HIB_HEADER_BYTES]) {
    for (uint32_t i = 0; i < HIB_HEADER_BYTES; i++) {
        out[i] = 0;
    }
    copy(out + AT_MAGIC, magic, sizeof magic);
    set(out + AT_VERSION, 4, h->version);
    copy(out + AT_BUILD_ID, h->build_id, HIB_BUILD_ID_BYTES);
    copy(out + AT_UUID, h->volume_uuid, HIB_UUID_BYTES);
    encode_sizes(h, out);
    set(out + AT_HEADER_CRC, 4, crc_of(out, AT_HEADER_CRC));
}

void hib_header_decode(const uint8_t in[HIB_HEADER_BYTES], struct hib_header *out) {
    out->version = (uint32_t)get(in + AT_VERSION, 4);
    copy(out->build_id, in + AT_BUILD_ID, HIB_BUILD_ID_BYTES);
    copy(out->volume_uuid, in + AT_UUID, HIB_UUID_BYTES);
    out->volume_log = get(in + AT_VOLUME_LOG, 8);
    out->ram_base = get(in + AT_RAM_BASE, 8);
    out->ram_bytes = get(in + AT_RAM_BYTES, 8);
    out->pages = get(in + AT_PAGES, 8);
    out->chunk_pages = (uint32_t)get(in + AT_CHUNK_PAGES, 4);
    out->chunks = (uint32_t)get(in + AT_CHUNKS, 4);
    out->frames_offset = get(in + AT_FRAMES, 8);
    out->crcs_offset = get(in + AT_CRCS, 8);
    out->pages_offset = get(in + AT_PAGES_AT, 8);
    out->restore_frame = get(in + AT_RESTORE, 8);
    out->snapshot_ns = get(in + AT_SNAPSHOT, 8);
    out->resume_cookie = get(in + AT_COOKIE, 8);
    out->frames_crc = (uint32_t)get(in + AT_FRAMES_CRC, 4);
    out->crcs_crc = (uint32_t)get(in + AT_CRCS_CRC, 4);
    out->snapshot_hart = get(in + AT_HART, 8);
    out->kernel_satp = get(in + AT_SATP, 8);
}

/* ── layout ────────────────────────────────────────────────────────────── */

/* a × b + c, or false when it does not fit in 64 bits. */
static bool mul_add(uint64_t a, uint64_t b, uint64_t c, uint64_t *out) {
    if (b != 0u && a > (UINT64_MAX - c) / b) {
        return false;
    }
    *out = a * b + c;
    return true;
}

/* `bytes` rounded up to whole pages, or false on overflow. */
static bool whole_pages(uint64_t bytes, uint64_t *out) {
    if (bytes > UINT64_MAX - (HIB_PAGE_BYTES - 1u)) {
        return false;
    }
    *out = (bytes + HIB_PAGE_BYTES - 1u) / HIB_PAGE_BYTES * HIB_PAGE_BYTES;
    return true;
}

bool hib_layout(uint64_t pages, uint32_t chunk_pages, struct hib_header *h, uint64_t *file_bytes) {
    uint64_t chunks, frames_bytes, crcs_bytes;
    if (chunk_pages == 0u || chunk_pages > MAX_CHUNK_PAGES || pages == 0u) {
        return false;
    }
    chunks = pages / chunk_pages + (pages % chunk_pages != 0u ? 1u : 0u);
    if (chunks > UINT32_MAX || !mul_add(pages, 8u, 0u, &frames_bytes) ||
        !whole_pages(frames_bytes, &frames_bytes) || !whole_pages(chunks * 4u, &crcs_bytes)) {
        return false;
    }
    h->chunk_pages = chunk_pages;
    h->chunks = (uint32_t)chunks;
    h->frames_offset = HIB_HEADER_BYTES;
    h->crcs_offset = HIB_HEADER_BYTES + frames_bytes;
    if (h->crcs_offset < frames_bytes || h->crcs_offset > UINT64_MAX - crcs_bytes) {
        return false;
    }
    h->pages_offset = h->crcs_offset + crcs_bytes;
    return mul_add(pages, HIB_PAGE_BYTES, h->pages_offset, file_bytes);
}

/* Whether the header's sizes and offsets are the ones `hib_layout` gives
 * for its page count: nothing else is accepted, so no table can overlap
 * another or the pages. */
static enum hib_verdict judge_layout(const struct hib_header *h, uint64_t file_bytes) {
    struct hib_header want = *h;
    uint64_t need = 0;
    if (h->pages > h->ram_bytes / HIB_PAGE_BYTES ||
        !hib_layout(h->pages, h->chunk_pages, &want, &need) || want.chunks != h->chunks ||
        want.frames_offset != h->frames_offset || want.crcs_offset != h->crcs_offset ||
        want.pages_offset != h->pages_offset) {
        return HIB_BAD_LAYOUT;
    }
    return need > file_bytes ? HIB_TRUNCATED : HIB_OK;
}

/* ── checks ────────────────────────────────────────────────────────────── */

/* Whether `addr` is a whole page of usable memory: in RAM, above the
 * firmware. */
static bool usable_page(uint64_t addr, const struct hib_expect *want) {
    return addr % HIB_PAGE_BYTES == 0u && addr >= want->ram_base && addr >= want->firmware_end &&
           addr - want->ram_base < want->ram_bytes &&
           want->ram_bytes - (addr - want->ram_base) >= HIB_PAGE_BYTES;
}

/* The first three checks: it is an image, it is whole, it is this format. */
static enum hib_verdict judge_the_bytes(const uint8_t *in) {
    if (all_zero(in + AT_MAGIC, sizeof magic)) {
        return HIB_NONE;
    }
    if (!same(in + AT_MAGIC, magic, sizeof magic)) {
        return HIB_BAD_MAGIC;
    }
    if (crc_of(in, AT_HEADER_CRC) != (uint32_t)get(in + AT_HEADER_CRC, 4)) {
        return HIB_BAD_CRC;
    }
    if (get(in + AT_VERSION, 4) != HIB_VERSION || !all_zero(in + AT_FIELDS_END, AT_HEADER_CRC - AT_FIELDS_END)) {
        return HIB_BAD_VERSION;
    }
    return HIB_OK;
}

/* The checks against this machine and this disk. */
static enum hib_verdict judge_the_fit(const struct hib_header *h, const struct hib_expect *want) {
    if (!same(h->build_id, want->build_id, HIB_BUILD_ID_BYTES)) {
        return HIB_OTHER_BUILD;
    }
    if (h->ram_base != want->ram_base || h->ram_bytes != want->ram_bytes) {
        return HIB_OTHER_MEMORY;
    }
    if (!same(h->volume_uuid, want->volume_uuid, HIB_UUID_BYTES)) {
        return HIB_OTHER_VOLUME;
    }
    if (h->volume_log != want->volume_log) {
        return HIB_STALE;
    }
    return usable_page(h->restore_frame, want) ? HIB_OK : HIB_BAD_RESTORE;
}

enum hib_verdict hib_header_check(const uint8_t in[HIB_HEADER_BYTES], const struct hib_expect *want,
                                  struct hib_header *out) {
    enum hib_verdict v = judge_the_bytes(in);
    if (v != HIB_OK) {
        return v;
    }
    hib_header_decode(in, out);
    v = judge_layout(out, want->file_bytes);
    return v != HIB_OK ? v : judge_the_fit(out, want);
}

uint64_t hib_frame(const uint8_t *table, uint64_t i) {
    return get(table + i * 8u, 8);
}

enum hib_verdict hib_frames_check(const uint8_t *table, uint64_t bytes, const struct hib_header *h,
                                  const struct hib_expect *want) {
    uint64_t last = 0;
    if (h->pages > bytes / 8u || crc_of(table, h->pages * 8u) != h->frames_crc) {
        return HIB_BAD_TABLE;
    }
    for (uint64_t i = 0; i < h->pages; i++) {
        uint64_t f = hib_frame(table, i);
        if (!usable_page(f, want) || f == h->restore_frame || (i > 0u && f <= last)) {
            return HIB_BAD_FRAMES;
        }
        last = f;
    }
    return HIB_OK;
}

enum hib_verdict hib_crcs_check(const uint8_t *table, uint64_t bytes, const struct hib_header *h) {
    uint64_t need = (uint64_t)h->chunks * 4u;
    return need <= bytes && crc_of(table, need) == h->crcs_crc ? HIB_OK : HIB_BAD_TABLE;
}

uint32_t hib_chunk_crc(const void *pages, uint64_t bytes) {
    return crc_of(pages, bytes);
}

enum hib_verdict hib_chunk_check(const uint8_t *crcs, uint32_t i, const void *pages, uint64_t bytes) {
    return crc_of(pages, bytes) == (uint32_t)get(crcs + (uint64_t)i * 4u, 4) ? HIB_OK : HIB_BAD_CHUNK;
}
