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
#define AT_CHUNK_TABLE 112u
#define AT_PAGES_AT 120u
#define AT_RESTORE 128u
#define AT_SNAPSHOT 136u
#define AT_COOKIE 144u
#define AT_FRAMES_CRC 152u
#define AT_CHUNKS_CRC 156u
#define AT_HART 160u
#define AT_SATP 168u
#define AT_STORED 176u
#define AT_FIELDS_END 184u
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
    set(out + AT_CHUNK_TABLE, 8, h->chunks_offset);
    set(out + AT_PAGES_AT, 8, h->pages_offset);
    set(out + AT_RESTORE, 8, h->restore_frame);
    set(out + AT_SNAPSHOT, 8, h->snapshot_ns);
    set(out + AT_COOKIE, 8, h->resume_cookie);
    set(out + AT_FRAMES_CRC, 4, h->frames_crc);
    set(out + AT_CHUNKS_CRC, 4, h->chunks_crc);
    set(out + AT_HART, 8, h->snapshot_hart);
    set(out + AT_SATP, 8, h->kernel_satp);
    set(out + AT_STORED, 8, h->stored_pages);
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
    out->chunks_offset = get(in + AT_CHUNK_TABLE, 8);
    out->pages_offset = get(in + AT_PAGES_AT, 8);
    out->restore_frame = get(in + AT_RESTORE, 8);
    out->snapshot_ns = get(in + AT_SNAPSHOT, 8);
    out->resume_cookie = get(in + AT_COOKIE, 8);
    out->frames_crc = (uint32_t)get(in + AT_FRAMES_CRC, 4);
    out->chunks_crc = (uint32_t)get(in + AT_CHUNKS_CRC, 4);
    out->snapshot_hart = get(in + AT_HART, 8);
    out->kernel_satp = get(in + AT_SATP, 8);
    out->stored_pages = get(in + AT_STORED, 8);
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
    uint64_t chunks, frames_bytes, table_bytes;
    if (chunk_pages == 0u || chunk_pages > MAX_CHUNK_PAGES || pages == 0u) {
        return false;
    }
    chunks = pages / chunk_pages + (pages % chunk_pages != 0u ? 1u : 0u);
    if (chunks > UINT32_MAX || !mul_add(pages, 8u, 0u, &frames_bytes) ||
        !whole_pages(frames_bytes, &frames_bytes) || !whole_pages(chunks * HIB_CHUNK_ENTRY_BYTES, &table_bytes)) {
        return false;
    }
    h->chunk_pages = chunk_pages;
    h->chunks = (uint32_t)chunks;
    h->frames_offset = HIB_HEADER_BYTES;
    h->chunks_offset = HIB_HEADER_BYTES + frames_bytes;
    if (h->chunks_offset < frames_bytes || h->chunks_offset > UINT64_MAX - table_bytes) {
        return false;
    }
    h->pages_offset = h->chunks_offset + table_bytes;
    return mul_add(pages, HIB_PAGE_BYTES, h->pages_offset, file_bytes);
}

/* Whether the header's sizes and offsets are the ones `hib_layout` gives
 * for its page count: nothing else is accepted, so no table can overlap
 * another or the pages. The chunks may take fewer pages than raw, never
 * more; what they take must be in the file. */
static enum hib_verdict judge_layout(const struct hib_header *h, uint64_t file_bytes) {
    struct hib_header want = *h;
    uint64_t raw = 0;
    if (h->pages > h->ram_bytes / HIB_PAGE_BYTES ||
        !hib_layout(h->pages, h->chunk_pages, &want, &raw) || want.chunks != h->chunks ||
        want.frames_offset != h->frames_offset || want.chunks_offset != h->chunks_offset ||
        want.pages_offset != h->pages_offset || h->stored_pages > h->pages || h->stored_pages < h->chunks) {
        return HIB_BAD_LAYOUT;
    }
    if (file_bytes < h->pages_offset) {
        return HIB_TRUNCATED;
    }
    return h->stored_pages > (file_bytes - h->pages_offset) / HIB_PAGE_BYTES ? HIB_TRUNCATED : HIB_OK;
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

void hib_chunk_get(const uint8_t *table, uint32_t i, struct hib_chunk *out) {
    const uint8_t *e = table + (uint64_t)i * HIB_CHUNK_ENTRY_BYTES;
    out->crc = (uint32_t)get(e, 4);
    out->stored_bytes = (uint32_t)get(e + 4, 4);
    out->stored_pages = (uint32_t)get(e + 8, 4);
}

void hib_chunk_put(uint8_t *table, uint32_t i, const struct hib_chunk *c) {
    uint8_t *e = table + (uint64_t)i * HIB_CHUNK_ENTRY_BYTES;
    set(e, 4, c->crc);
    set(e + 4, 4, c->stored_bytes);
    set(e + 8, 4, c->stored_pages);
    set(e + 12, 4, 0u);
}

uint64_t hib_chunk_pages(const struct hib_header *h, uint32_t i) {
    uint64_t first = (uint64_t)i * h->chunk_pages;
    return first >= h->pages ? 0u : (h->pages - first < h->chunk_pages ? h->pages - first : h->chunk_pages);
}

/* One entry, as `hib_chunks_check` judges it. */
static bool entry_is_sound(const uint8_t *table, uint32_t i, const struct hib_header *h) {
    struct hib_chunk c;
    uint64_t raw = hib_chunk_pages(h, i);
    hib_chunk_get(table, i, &c);
    if (get(table + (uint64_t)i * HIB_CHUNK_ENTRY_BYTES + 12u, 4) != 0u) {
        return false;
    }
    if (c.stored_bytes == 0u) {
        return c.stored_pages == raw;
    }
    return c.stored_pages != 0u && c.stored_pages < raw &&
           c.stored_bytes > (uint64_t)(c.stored_pages - 1u) * HIB_PAGE_BYTES &&
           c.stored_bytes <= (uint64_t)c.stored_pages * HIB_PAGE_BYTES;
}

enum hib_verdict hib_chunks_check(const uint8_t *table, uint64_t bytes, const struct hib_header *h) {
    uint64_t need = (uint64_t)h->chunks * HIB_CHUNK_ENTRY_BYTES;
    uint64_t total = 0;
    if (need > bytes || crc_of(table, need) != h->chunks_crc) {
        return HIB_BAD_TABLE;
    }
    for (uint32_t i = 0; i < h->chunks; i++) {
        struct hib_chunk c;
        if (!entry_is_sound(table, i, h)) {
            return HIB_BAD_TABLE;
        }
        hib_chunk_get(table, i, &c);
        total += c.stored_pages;
    }
    return total == h->stored_pages ? HIB_OK : HIB_BAD_TABLE;
}

uint32_t hib_chunk_crc(const void *pages, uint64_t bytes) {
    return crc_of(pages, bytes);
}

enum hib_verdict hib_chunk_check(const uint8_t *table, uint32_t i, const void *pages, uint64_t bytes) {
    struct hib_chunk c;
    hib_chunk_get(table, i, &c);
    return crc_of(pages, bytes) == c.crc ? HIB_OK : HIB_BAD_CHUNK;
}
