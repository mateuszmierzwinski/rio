/* filekind — a file's kind from its first bytes (src/filekind.h). One table
 * of signatures in a deliberate order (see `signatures`), a second for what
 * text is written in, and small readers for the containers that say more
 * inside. Every reader goes through has/byte_at, which answer for the
 * buffer's length; nothing indexes the bytes on a length a file stated. */
#include "filekind.h"

#include <stdbool.h>
#include <string.h>

#define COUNT(table) (sizeof(table) / sizeof((table)[0]))

/* The bytes given: the only thing any reader below may look at. */
struct bytes {
    const uint8_t *p;
    size_t n;
};

/* A reader that looks further into a format: the kind it finds, or
 * FILEKIND_UNKNOWN when the bytes are not that format after all. */
typedef enum filekind (*teller)(struct bytes b);

/* ── reading inside the buffer ───────────────────────────────────────────── */

/* Whether len bytes from `at` are all inside the buffer; written so that no
 * sum can wrap. */
static bool has(struct bytes b, size_t at, size_t len) {
    return at <= b.n && len <= b.n - at;
}

/* The byte at `at`, or 0 past the end. */
static uint8_t byte_at(struct bytes b, size_t at) {
    return at < b.n ? b.p[at] : 0;
}

static uint32_t le16(struct bytes b, size_t at) {
    return (uint32_t)byte_at(b, at) | (uint32_t)byte_at(b, at + 1) << 8;
}

static uint32_t be16(struct bytes b, size_t at) {
    return (uint32_t)byte_at(b, at) << 8 | (uint32_t)byte_at(b, at + 1);
}

static uint32_t le32(struct bytes b, size_t at) {
    return le16(b, at) | le16(b, at + 2) << 16;
}

static uint32_t be32(struct bytes b, size_t at) {
    return be16(b, at) << 16 | be16(b, at + 2);
}

static uint64_t be64(struct bytes b, size_t at) {
    return (uint64_t)be32(b, at) << 32 | be32(b, at + 4);
}

/* Whether the len bytes at `at` are there and are exactly `words`. */
static bool same(struct bytes b, size_t at, const char *words, size_t len) {
    return has(b, at, len) && memcmp(b.p + at, words, len) == 0;
}

/* The buffer from `at` on (empty when `at` is past the end). */
static struct bytes from(struct bytes b, size_t at) {
    size_t skip = at < b.n ? at : b.n;
    return (struct bytes){b.p + skip, b.n - skip};
}

/* ── characters ──────────────────────────────────────────────────────────── */

/* The control characters text may hold: BS, TAB, LF, FF, CR and ESC (a log
 * with colours in it is still text). */
#define TEXT_CONTROLS ((1u << 8) | (1u << 9) | (1u << 10) | (1u << 12) | (1u << 13) | (1u << 27))

static bool ascii_is_text(uint8_t c) {
    return c < 0x20 ? ((TEXT_CONTROLS >> c) & 1u) != 0 : c < 0x7F;
}

static bool is_blank(uint8_t c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static uint8_t lower(uint8_t c) {
    return c >= 'A' && c <= 'Z' ? (uint8_t)(c + 32) : c;
}

static bool is_letter(uint8_t c) {
    return lower(c) >= 'a' && lower(c) <= 'z';
}

/* The first place at or after `at` that is not blank (the end, if none). */
static size_t after_blanks(struct bytes b, size_t at) {
    while (at < b.n && is_blank(b.p[at])) {
        at++;
    }
    return at;
}

/* Whether the text at `at` begins with `words` (given in small letters),
 * capitals or not. */
static bool text_starts(struct bytes b, size_t at, const char *words) {
    size_t len = strlen(words);
    if (!has(b, at, len)) {
        return false;
    }
    for (size_t i = 0; i < len; i++) {
        if (lower(b.p[at + i]) != (uint8_t)words[i]) {
            return false;
        }
    }
    return true;
}

/* ── sound: MP3, Ogg, ID3 ────────────────────────────────────────────────── */

#define MP3_FRAMES_READ 3u /* headers followed one to the next before it is believed */
#define MP3_FRAMES_NEEDED 2u

/* Layer III bit rates in kbit/s by the header's index: MPEG-2 and 2.5, then
 * MPEG-1. 0 is an index the format forbids (or "free", which cannot be
 * followed). */
static const uint16_t mp3_kbps[2][16] = {{0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
                                         {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}};

/* Sample rates by the header's version (2.5, reserved, 2, 1) and index. */
static const uint16_t mp3_hz[4][4] = {{11025, 12000, 8000, 0}, {0, 0, 0, 0}, {22050, 24000, 16000, 0}, {44100, 48000, 32000, 0}};

/* The length of the MPEG Layer III frame whose header is at `at`, or 0 when
 * those four bytes are not such a header. Never under 24, so following
 * frames always moves on. */
static size_t mp3_frame_length(struct bytes b, size_t at) {
    uint32_t h = be32(b, at), version = (h >> 19) & 3u, layer = (h >> 17) & 3u;
    uint32_t kbps = mp3_kbps[version == 3u][(h >> 12) & 15u], hz = mp3_hz[version][(h >> 10) & 3u];
    if (!has(b, at, 4) || (h & 0xFFE00000u) != 0xFFE00000u || layer != 1u || kbps == 0 || hz == 0) {
        return 0;
    }
    return (version == 3u ? 144000u : 72000u) * kbps / hz + ((h >> 9) & 1u);
}

/* MP3 without a tag: a frame header at the start is eleven set bits, which
 * chance supplies often, so each frame's length must lead to the next
 * header, as far as MP3_FRAMES_READ of them or the buffer's end. */
static enum filekind mp3_frames(struct bytes b) {
    size_t at = 0;
    uint32_t frames = 0;
    while (frames < MP3_FRAMES_READ && has(b, at, 4)) {
        size_t len = mp3_frame_length(b, at);
        if (len == 0) {
            return FILEKIND_UNKNOWN;
        }
        frames++;
        at += len;
    }
    return frames >= MP3_FRAMES_NEEDED ? FILEKIND_MP3 : FILEKIND_UNKNOWN;
}

/* An ID3v2 tag, which is how most MP3 files begin: its version is 2, 3 or
 * 4, its revision never 0xFF, and its four size bytes keep their top bit
 * clear. Words that merely start "ID3" fail that. */
static enum filekind id3_tag(struct bytes b) {
    if (!has(b, 0, 10) || b.p[3] < 2 || b.p[3] > 4 || b.p[4] == 0xFF) {
        return FILEKIND_UNKNOWN;
    }
    return ((b.p[6] | b.p[7] | b.p[8] | b.p[9]) & 0x80) == 0 ? FILEKIND_MP3 : FILEKIND_UNKNOWN;
}

/* What an Ogg stream carries, from the packet its first page begins with:
 * the page header is 27 bytes and a table of as many bytes as its byte 26
 * says. A stream version that is not 0 is no Ogg this knows. */
static enum filekind ogg_codec(struct bytes b) {
    static const struct {
        const char *words;
        enum filekind kind;
    } codecs[] = {{"\x01vorbis", FILEKIND_OGG_VORBIS}, {"OpusHead", FILEKIND_OGG_OPUS}};
    size_t packet = 27u + byte_at(b, 26);
    if (has(b, 4, 1) && b.p[4] != 0) {
        return FILEKIND_UNKNOWN;
    }
    for (size_t i = 0; i < COUNT(codecs); i++) {
        if (same(b, packet, codecs[i].words, strlen(codecs[i].words))) {
            return codecs[i].kind;
        }
    }
    return FILEKIND_OGG;
}

/* ── film: MP4 and QuickTime, Matroska, transport streams, H.264 ─────────── */

/* Where the "ftyp" box at the start ends, held inside the buffer: a size of
 * 0 means "to the file's end", 1 that the real size is the 64-bit number
 * after the name, and anything past the buffer is the buffer's end. */
static size_t ftyp_end(struct bytes b) {
    uint32_t size = be32(b, 0);
    uint64_t whole = size == 1u ? be64(b, 8) : size;
    return whole == 0 || whole > b.n ? b.n : (size_t)whole;
}

/* The kind a four-letter brand at `at` settles, or FILEKIND_UNKNOWN for a
 * brand that says no more than "MP4" (isom, mp42, avc1 and the rest). */
static enum filekind brand_kind(struct bytes b, size_t at) {
    static const struct {
        const char *brand;
        enum filekind kind;
    } brands[] = {{"M4A ", FILEKIND_M4A}, {"M4B ", FILEKIND_M4A}, {"M4P ", FILEKIND_M4A}, {"M4V ", FILEKIND_MP4}, {"qt  ", FILEKIND_MOV}};
    for (size_t i = 0; i < COUNT(brands); i++) {
        if (same(b, at, brands[i].brand, 4)) {
            return brands[i].kind;
        }
    }
    return FILEKIND_UNKNOWN;
}

/* An MP4-family file by its "ftyp" box: the major brand, then the compatible
 * ones (after the 4-byte minor version) while they are inside the box, the
 * first that settles it winning; a film when none does. A box too small to
 * hold a brand is not believed. */
static enum filekind mp4_brand(struct bytes b) {
    uint32_t size = be32(b, 0);
    size_t first = size == 1u ? 16 : 8, end = ftyp_end(b);
    enum filekind kind = FILEKIND_UNKNOWN;
    if (size >= 2u && size < 12u) {
        return FILEKIND_UNKNOWN;
    }
    for (size_t at = first; kind == FILEKIND_UNKNOWN && has(b, at, 4) && at + 4 <= end; at += at == first ? 8 : 4) {
        kind = brand_kind(b, at);
    }
    return kind != FILEKIND_UNKNOWN ? kind : FILEKIND_MP4;
}

/* Whether the four bytes at `at` could all be characters of text. */
static bool four_of_text(struct bytes b, size_t at) {
    return ascii_is_text(byte_at(b, at)) && ascii_is_text(byte_at(b, at + 1)) && ascii_is_text(byte_at(b, at + 2)) &&
           ascii_is_text(byte_at(b, at + 3));
}

/* A QuickTime film from before "ftyp": it starts with one of the atoms such
 * files start with. The atom's name alone would take "The free ..." for a
 * film, so the size before it must be a possible one and not four more
 * characters of text. */
static enum filekind quicktime_atom(struct bytes b) {
    static const char *const atoms[] = {"moov", "mdat", "free", "skip", "wide", "pnot"};
    uint32_t size = be32(b, 0);
    if (!has(b, 0, 8) || (size != 1u && size < 8u) || four_of_text(b, 0)) {
        return FILEKIND_UNKNOWN;
    }
    for (size_t i = 0; i < COUNT(atoms); i++) {
        if (same(b, 4, atoms[i], 4)) {
            return FILEKIND_MOV;
        }
    }
    return FILEKIND_UNKNOWN;
}

/* An EBML number at `at` into *value: its first byte's leading zeros say how
 * many bytes it has (1 to 8). With `marker` the length bit stays in, as it
 * does in an element's name. The bytes it took, or 0 when it is cut short or
 * is no number. */
static size_t ebml_number_at(struct bytes b, size_t at, bool marker, uint64_t *value) {
    uint8_t first = byte_at(b, at);
    size_t len = 1;
    while (len <= 8 && (first & (0x80u >> (len - 1))) == 0) {
        len++;
    }
    if (len > 8 || !has(b, at, len)) {
        return 0;
    }
    *value = marker ? first : first & (0xFFu >> len);
    for (size_t i = 1; i < len; i++) {
        *value = (*value << 8) | b.p[at + i];
    }
    return len;
}

/* One EBML element: its name, how long it says its contents are (which may
 * be anything at all), and where they start (inside the buffer). */
struct ebml_element {
    uint64_t id, size;
    size_t data;
};

/* The element whose name starts at `at`. False when its name or size is cut
 * short. */
static bool ebml_element_at(struct bytes b, size_t at, struct ebml_element *e) {
    size_t id = ebml_number_at(b, at, true, &e->id);
    size_t size = id != 0 ? ebml_number_at(b, at + id, false, &e->size) : 0;
    e->data = at + id + size;
    return size != 0;
}

#define EBML_DOCTYPE 0x4282u

/* What a DocType element names: WebM, or Matroska for "matroska" and for
 * any type this does not know (it is still that container). */
static enum filekind doctype_kind(struct bytes b, const struct ebml_element *doctype) {
    return doctype->size == 4 && same(b, doctype->data, "webm", 4) ? FILEKIND_WEBM : FILEKIND_MATROSKA;
}

/* Matroska or WebM, by the DocType inside the EBML header the file starts
 * with. The header's elements are walked only inside both the header's
 * stated length and the buffer; one that claims to run past either ends the
 * walk, and the answer is then the container's own name. */
static enum filekind ebml_doctype(struct bytes b) {
    struct ebml_element head, e;
    size_t end = b.n;
    if (!ebml_element_at(b, 0, &head)) {
        return FILEKIND_MATROSKA;
    }
    if (head.size < b.n - head.data) {
        end = head.data + (size_t)head.size;
    }
    for (size_t at = head.data; at < end && ebml_element_at(b, at, &e); at = e.data + (size_t)e.size) {
        if (e.data > end || e.size > end - e.data) {
            break;
        }
        if (e.id == EBML_DOCTYPE) {
            return doctype_kind(b, &e);
        }
    }
    return FILEKIND_MATROSKA;
}

#define TS_SYNC 0x47u
#define TS_PACKETS_READ 5u
#define TS_PACKETS_NEEDED 3u

/* Whether a sync byte stands at `first` and at every `size` after it, for
 * TS_PACKETS_READ packets or to the buffer's end; fewer than
 * TS_PACKETS_NEEDED of them prove nothing (0x47 is the letter G). */
static bool ts_syncs(struct bytes b, size_t first, size_t size) {
    for (size_t packet = 0; packet < TS_PACKETS_READ; packet++) {
        size_t at = first + packet * size;
        if (!has(b, at, 1)) {
            return packet >= TS_PACKETS_NEEDED;
        }
        if (b.p[at] != TS_SYNC) {
            return false;
        }
    }
    return true;
}

/* An MPEG transport stream in one of its three packings: 188 bytes, 192
 * with a 4-byte time before each packet (M2TS), 204 with error correction. */
static enum filekind transport_stream(struct bytes b) {
    static const struct {
        size_t first, size;
    } packings[] = {{0, 188}, {4, 192}, {0, 204}};
    for (size_t i = 0; i < COUNT(packings); i++) {
        if (ts_syncs(b, packings[i].first, packings[i].size)) {
            return FILEKIND_MPEG_TS;
        }
    }
    return FILEKIND_UNKNOWN;
}

#define H264_ZEROS_MOST 8u

/* What a NAL unit that may open an H.264 stream must say of itself. */
enum nal_opening { NAL_NEVER_FIRST, NAL_REFERENCE, NAL_NOT_REFERENCE };

/* By NAL unit type: a stream opens with an access unit delimiter (9) or SEI
 * (6), which are never reference data, or with parameter sets (7, 8) or an
 * IDR slice (5), which always are. */
static const uint8_t nal_openings[32] = {[5] = NAL_REFERENCE, [6] = NAL_NOT_REFERENCE, [7] = NAL_REFERENCE, [8] = NAL_REFERENCE,
                                         [9] = NAL_NOT_REFERENCE};

/* A raw H.264 stream (Annex B): zero bytes, a 1, and a NAL header that could
 * open one. The start code is three bytes many formats share (an MPEG
 * program stream, an icon), so the header must have its forbidden bit clear
 * and a reference field that agrees with its type. */
static enum filekind h264_stream(struct bytes b) {
    size_t zeros = 0;
    while (zeros < H264_ZEROS_MOST && has(b, zeros, 1) && b.p[zeros] == 0) {
        zeros++;
    }
    uint8_t nal = byte_at(b, zeros + 1), opening = nal_openings[nal & 31u];
    bool reference = ((nal >> 5) & 3u) != 0;
    if (zeros < 2 || byte_at(b, zeros) != 1 || !has(b, zeros + 1, 1) || (nal & 0x80u) != 0) {
        return FILEKIND_UNKNOWN;
    }
    if (opening == NAL_NEVER_FIRST || reference != (opening == NAL_REFERENCE)) {
        return FILEKIND_UNKNOWN;
    }
    return FILEKIND_H264;
}

/* ── pictures with weak signatures: BMP, ICO ─────────────────────────────── */

/* A BMP: "BM" is two letters, so the reserved words after the size must be
 * zero and the header that follows must have one of the lengths the format
 * has ever had. */
static enum filekind bmp_header(struct bytes b) {
    static const uint8_t lengths[] = {12, 40, 52, 56, 64, 108, 124};
    uint32_t length = le32(b, 14);
    if (!has(b, 0, 18) || le32(b, 6) != 0) {
        return FILEKIND_UNKNOWN;
    }
    for (size_t i = 0; i < COUNT(lengths); i++) {
        if (length == lengths[i]) {
            return FILEKIND_BMP;
        }
    }
    return FILEKIND_UNKNOWN;
}

/* An icon file: after its four signature bytes (which are mostly zeros), a
 * count that is not 0 and a first entry that makes sense: its reserved byte
 * 0, some bytes of picture, placed after the directory. */
static enum filekind ico_directory(struct bytes b) {
    uint32_t count = le16(b, 4), bytes = le32(b, 14), place = le32(b, 18);
    bool sound = has(b, 0, 22) && count != 0 && b.p[9] == 0 && bytes != 0 && place >= 6u + 16u * count;
    return sound ? FILEKIND_ICO : FILEKIND_UNKNOWN;
}

/* ── archives: ZIP and what is packed as one ─────────────────────────────── */

#define ZIP_ENTRY_SIGNATURE "PK\3\4"
#define ZIP_HEADER 30u      /* an entry's fixed part; its name follows */
#define ZIP_FLAGS 6u        /* bit 3: the sizes come after the data, not here */
#define ZIP_PACKED_SIZE 18u
#define ZIP_NAME_LENGTH 26u
#define ZIP_EXTRA_LENGTH 28u
#define ZIP_ENTRIES_READ 16u

/* Where the data of the entry at `entry` starts, by the lengths it states:
 * a place that may be far past the buffer, to be asked of `has`. */
static uint64_t zip_data(struct bytes b, size_t entry) {
    return (uint64_t)entry + ZIP_HEADER + le16(b, entry + ZIP_NAME_LENGTH) + le16(b, entry + ZIP_EXTRA_LENGTH);
}

/* Whether the entry at `entry` is named exactly `name`. */
static bool zip_name_is(struct bytes b, size_t entry, const char *name) {
    size_t len = strlen(name);
    return le16(b, entry + ZIP_NAME_LENGTH) == len && same(b, entry + ZIP_HEADER, name, len);
}

/* What the stored "mimetype" entry of an EPUB or an OpenDocument file says
 * the archive is; FILEKIND_UNKNOWN for a type not known here or cut off. */
static enum filekind zip_mimetype(struct bytes b, size_t entry) {
    static const struct {
        const char *words;
        enum filekind kind;
    } types[] = {{"application/epub+zip", FILEKIND_EPUB}, {"application/vnd.oasis.opendocument.", FILEKIND_ODF}};
    uint64_t data = zip_data(b, entry);
    for (size_t i = 0; data <= b.n && i < COUNT(types); i++) {
        if (same(b, (size_t)data, types[i].words, strlen(types[i].words))) {
            return types[i].kind;
        }
    }
    return FILEKIND_UNKNOWN;
}

/* What one entry's name tells of the whole archive, or FILEKIND_UNKNOWN. */
static enum filekind zip_entry_kind(struct bytes b, size_t entry) {
    static const struct {
        const char *name;
        enum filekind kind;
    } names[] = {{"[Content_Types].xml", FILEKIND_OOXML}, {"_rels/.rels", FILEKIND_OOXML}, {"META-INF/MANIFEST.MF", FILEKIND_JAR}};
    if (zip_name_is(b, entry, "mimetype")) {
        return zip_mimetype(b, entry);
    }
    for (size_t i = 0; i < COUNT(names); i++) {
        if (zip_name_is(b, entry, names[i].name)) {
            return names[i].kind;
        }
    }
    return FILEKIND_UNKNOWN;
}

/* Where the entry after the one at `entry` starts, or 0 when that cannot be
 * known: the sizes are written after the data, or the place the lengths
 * give is past the buffer. Always further on than `entry`. */
static size_t zip_entry_after(struct bytes b, size_t entry) {
    uint64_t next = zip_data(b, entry) + le32(b, entry + ZIP_PACKED_SIZE);
    bool sizes_follow = (le16(b, entry + ZIP_FLAGS) & 8u) != 0;
    return sizes_follow || next > b.n ? 0 : (size_t)next;
}

/* A ZIP, or the document or program that is packed as one, told by its
 * first entries' names for as far as they can be followed in the buffer. */
static enum filekind zip_contents(struct bytes b) {
    size_t entry = 0;
    for (uint32_t read = 0; read < ZIP_ENTRIES_READ && same(b, entry, ZIP_ENTRY_SIGNATURE, 4) && has(b, entry, ZIP_HEADER); read++) {
        enum filekind kind = zip_entry_kind(b, entry);
        if (kind != FILEKIND_UNKNOWN) {
            return kind;
        }
        entry = zip_entry_after(b, entry);
        if (entry == 0) {
            break;
        }
    }
    return FILEKIND_ZIP;
}

/* ── programs: ELF ───────────────────────────────────────────────────────── */

#define ELF_CLASS 4u
#define ELF_BYTE_ORDER 5u /* 2: most significant byte first */
#define ELF_MACHINE 18u
#define ELF_READ 20u

/* The machine an ELF file is for, by its class (1: 32-bit, 2: 64-bit) and
 * its machine number, read in the byte order the file names. */
static enum filekind elf_machine(struct bytes b) {
    static const struct {
        uint8_t class;
        uint16_t machine;
        enum filekind kind;
    } machines[] = {{2, 243, FILEKIND_ELF_RISCV64}, {1, 243, FILEKIND_ELF_RISCV32}, {2, 62, FILEKIND_ELF_X86_64},
                    {2, 183, FILEKIND_ELF_AARCH64}, {1, 40, FILEKIND_ELF_ARM},      {1, 3, FILEKIND_ELF_X86}};
    uint32_t machine = byte_at(b, ELF_BYTE_ORDER) == 2 ? be16(b, ELF_MACHINE) : le16(b, ELF_MACHINE);
    for (size_t i = 0; has(b, 0, ELF_READ) && i < COUNT(machines); i++) {
        if (b.p[ELF_CLASS] == machines[i].class && machine == machines[i].machine) {
            return machines[i].kind;
        }
    }
    return FILEKIND_ELF_OTHER;
}

/* ── text ────────────────────────────────────────────────────────────────── */

/* The first bytes of well-formed UTF-8 characters: how long the character
 * is and what its second byte may be (which is where too-long forms,
 * surrogates and numbers past U+10FFFF are refused). */
static const struct utf8_lead {
    uint8_t from, to, len, second_from, second_to;
} utf8_leads[] = {{0xC2, 0xDF, 2, 0x80, 0xBF}, {0xE0, 0xE0, 3, 0xA0, 0xBF}, {0xE1, 0xEC, 3, 0x80, 0xBF}, {0xED, 0xED, 3, 0x80, 0x9F},
                  {0xEE, 0xEF, 3, 0x80, 0xBF}, {0xF0, 0xF0, 4, 0x90, 0xBF}, {0xF1, 0xF3, 4, 0x80, 0xBF}, {0xF4, 0xF4, 4, 0x80, 0x8F}};

static const struct utf8_lead *utf8_lead_of(uint8_t c) {
    for (size_t i = 0; i < COUNT(utf8_leads); i++) {
        if (c >= utf8_leads[i].from && c <= utf8_leads[i].to) {
            return &utf8_leads[i];
        }
    }
    return NULL;
}

/* The bytes of the UTF-8 character that starts at `at` (inside the buffer)
 * with a byte over 0x7F, or 0 when it is not well formed. A character the
 * buffer's end cuts is the rest of the buffer when the buffer is a full
 * FILEKIND_PEEK (the file goes on), and malformed in a whole short file. */
static size_t utf8_length(struct bytes b, size_t at) {
    const struct utf8_lead *lead = utf8_lead_of(b.p[at]);
    if (lead == NULL) {
        return 0;
    }
    for (size_t k = 1; k < lead->len; k++) {
        uint8_t c = byte_at(b, at + k), from = k == 1 ? lead->second_from : 0x80, to = k == 1 ? lead->second_to : 0xBF;
        if (!has(b, at + k, 1)) {
            return b.n >= FILEKIND_PEEK ? b.n - at : 0;
        }
        if (c < from || c > to) {
            return 0;
        }
    }
    return lead->len;
}

/* Whether every byte is text, and which: ASCII, UTF-8 when any character is
 * past it, FILEKIND_UNKNOWN for a NUL, another control character or a
 * malformed sequence anywhere. */
static enum filekind plain_text(struct bytes b) {
    enum filekind kind = FILEKIND_TEXT_ASCII;
    size_t at = 0;
    while (at < b.n) {
        bool ascii = b.p[at] < 0x80;
        size_t len = ascii ? ascii_is_text(b.p[at]) : utf8_length(b, at);
        if (len == 0) {
            return FILEKIND_UNKNOWN;
        }
        kind = ascii ? kind : FILEKIND_TEXT_UTF8;
        at += len;
    }
    return kind;
}

/* UTF-16 after its byte order mark: no character of it is U+0000, which is
 * what a binary file that happens to start FF FE soon has. */
static enum filekind utf16_text(struct bytes b) {
    for (size_t at = 2; has(b, at, 2); at += 2) {
        if (b.p[at] == 0 && b.p[at + 1] == 0) {
            return FILEKIND_UNKNOWN;
        }
    }
    return FILEKIND_TEXT_UTF16;
}

/* A stretch of the buffer. */
struct span {
    size_t at, n;
};

/* The word at or after `from` on the same line: empty at the line's end. */
static struct span word_on_line(struct bytes b, size_t from) {
    struct span word = {from, 0};
    while (word.at < b.n && (b.p[word.at] == ' ' || b.p[word.at] == '\t')) {
        word.at++;
    }
    while (word.at + word.n < b.n && !is_blank(b.p[word.at + word.n])) {
        word.n++;
    }
    return word;
}

/* A path's last name: the part of `word` after its last '/'. */
static struct span leaf_of(struct bytes b, struct span word) {
    struct span leaf = word;
    for (size_t i = 0; i < word.n; i++) {
        if (b.p[word.at + i] == '/') {
            leaf.at = word.at + i + 1;
            leaf.n = word.n - i - 1;
        }
    }
    return leaf;
}

/* Whether `word` is the program `name`, alone or with a version after it
 * ("python", "python3", "python3.12"; not "pythonic"). */
static bool names_program(struct bytes b, struct span word, const char *name) {
    size_t len = strlen(name);
    if (word.n < len || memcmp(b.p + word.at, name, len) != 0) {
        return false;
    }
    for (size_t i = len; i < word.n; i++) {
        uint8_t c = b.p[word.at + i];
        if (c != '.' && (c < '0' || c > '9')) {
            return false;
        }
    }
    return true;
}

/* The program a "#!" line runs: the first word's last name, or, when that
 * is env, the first word after it that is not one of env's options. */
static struct span interpreter_of(struct bytes b) {
    struct span word = leaf_of(b, word_on_line(b, 2));
    if (!names_program(b, word, "env")) {
        return word;
    }
    do {
        word = word_on_line(b, word.at + word.n);
    } while (word.n > 0 && b.p[word.at] == '-');
    return leaf_of(b, word);
}

/* A script, by the interpreter its "#!" line names. */
static enum filekind script_interpreter(struct bytes b) {
    static const struct {
        const char *name;
        enum filekind kind;
    } interpreters[] = {{"sh", FILEKIND_SCRIPT_SHELL},      {"bash", FILEKIND_SCRIPT_SHELL},  {"dash", FILEKIND_SCRIPT_SHELL},
                        {"ash", FILEKIND_SCRIPT_SHELL},     {"zsh", FILEKIND_SCRIPT_SHELL},   {"ksh", FILEKIND_SCRIPT_SHELL},
                        {"python", FILEKIND_SCRIPT_PYTHON}, {"perl", FILEKIND_SCRIPT_PERL},   {"ruby", FILEKIND_SCRIPT_RUBY},
                        {"node", FILEKIND_SCRIPT_NODE},     {"nodejs", FILEKIND_SCRIPT_NODE}, {"lua", FILEKIND_SCRIPT_LUA}};
    struct span program = interpreter_of(b);
    for (size_t i = 0; i < COUNT(interpreters); i++) {
        if (names_program(b, program, interpreters[i].name)) {
            return interpreters[i].kind;
        }
    }
    return FILEKIND_SCRIPT_OTHER;
}

/* Where the name of the text's first element starts (after the first '<'
 * that a letter follows, so past "<?xml ...?>" and "<!DOCTYPE ...>"); the
 * buffer's end when it has none. */
static size_t first_element(struct bytes b) {
    for (size_t at = 0; at + 1 < b.n; at++) {
        if (b.p[at] == '<' && is_letter(b.p[at + 1])) {
            return at + 1;
        }
    }
    return b.n;
}

/* Whether a name ends at `at`: blank, '>', '/', or the buffer's end. */
static bool name_ends(struct bytes b, size_t at) {
    uint8_t c = byte_at(b, at);
    return at >= b.n || is_blank(c) || c == '>' || c == '/';
}

/* The kind the text's first element makes it: a picture for <svg>, a page
 * for <html>, FILEKIND_UNKNOWN for any other or none. */
static enum filekind markup_root(struct bytes b) {
    static const struct {
        const char *name;
        enum filekind kind;
    } roots[] = {{"svg", FILEKIND_SVG}, {"html", FILEKIND_HTML}};
    size_t name = first_element(b);
    for (size_t i = 0; i < COUNT(roots); i++) {
        if (text_starts(b, name, roots[i].name) && name_ends(b, name + strlen(roots[i].name))) {
            return roots[i].kind;
        }
    }
    return FILEKIND_UNKNOWN;
}

/* Text that declares itself XML: what its first element makes it, or XML. */
static enum filekind xml_document(struct bytes b) {
    enum filekind root = markup_root(b);
    return root != FILEKIND_UNKNOWN ? root : FILEKIND_XML;
}

/* Whether one of JSON's three bare words stands at `at`. */
static bool json_word_at(struct bytes b, size_t at) {
    static const char *const words[] = {"true", "false", "null"};
    for (size_t i = 0; i < COUNT(words); i++) {
        if (same(b, at, words[i], strlen(words[i]))) {
            return true;
        }
    }
    return false;
}

/* A cheap guess at JSON from how it opens: '{' then a key's quote or '}';
 * '[' then the start of a value. "[section]" of a settings file and
 * "{braces}" in prose do not open that way. Nothing further is parsed. */
static enum filekind json_opening(struct bytes b) {
    static const struct {
        char open;
        const char *then;
        bool words;
    } shapes[] = {{'{', "\"}", false}, {'[', "{[\"]-0123456789", true}};
    size_t at = after_blanks(b, 1);
    for (size_t i = 0; at < b.n && i < COUNT(shapes); i++) {
        bool value = memchr(shapes[i].then, b.p[at], strlen(shapes[i].then)) != NULL || (shapes[i].words && json_word_at(b, at));
        if (b.p[0] == (uint8_t)shapes[i].open && value) {
            return FILEKIND_JSON;
        }
    }
    return FILEKIND_UNKNOWN;
}

/* How text that is more than plain begins, in small letters, and what that
 * makes it or who tells. In order: the first row whose words are there and
 * that gives an answer wins. */
static const struct written_as {
    const char *words;
    enum filekind kind;
    teller tell;
} writings[] = {{"<?xml", FILEKIND_UNKNOWN, xml_document},
                {"<!doctype html", FILEKIND_HTML, NULL},
                {"<", FILEKIND_UNKNOWN, markup_root},
                {"{", FILEKIND_UNKNOWN, json_opening},
                {"[", FILEKIND_UNKNOWN, json_opening}};

/* What the text is written as, past a UTF-8 byte order mark and blank
 * lines, or FILEKIND_UNKNOWN for text that is only text. */
static enum filekind written_form(struct bytes b) {
    struct bytes body = from(b, same(b, 0, "\xEF\xBB\xBF", 3) ? 3 : 0);
    body = from(body, after_blanks(body, 0));
    for (size_t i = 0; i < COUNT(writings); i++) {
        if (text_starts(body, 0, writings[i].words)) {
            enum filekind kind = writings[i].tell != NULL ? writings[i].tell(body) : writings[i].kind;
            if (kind != FILEKIND_UNKNOWN) {
                return kind;
            }
        }
    }
    return FILEKIND_UNKNOWN;
}

/* Text, and the most that can be said of it: a script when its first two
 * bytes are "#!", then what it is written as, then only its encoding.
 * FILEKIND_UNKNOWN when any byte of the buffer is not text. */
static enum filekind text(struct bytes b) {
    enum filekind plain = plain_text(b), written;
    if (plain == FILEKIND_UNKNOWN) {
        return FILEKIND_UNKNOWN;
    }
    if (same(b, 0, "#!", 2)) {
        return script_interpreter(b);
    }
    written = written_form(b);
    return written != FILEKIND_UNKNOWN ? written : plain;
}

/* ── the table ───────────────────────────────────────────────────────────── */

/* One way of knowing a kind: `len` bytes at `at` that must equal `bytes`
 * where `mask` has bits set (no mask: everywhere), and then either the kind
 * outright or a teller that looks further. A row of no bytes is a teller
 * asked every time. */
struct signature {
    size_t at, len;
    const char *bytes, *mask;
    enum filekind kind;
    teller tell;
};

#define EXACT(at, bytes, kind) {at, sizeof(bytes) - 1, bytes, NULL, kind, NULL}
#define MASKED(at, bytes, mask, kind) {at, sizeof(bytes) - 1, bytes, mask, kind, NULL}
#define ASKED(at, bytes, tell) {at, sizeof(bytes) - 1, bytes, NULL, FILEKIND_UNKNOWN, tell}
#define ALWAYS_ASKED(tell) {0, 0, "", NULL, FILEKIND_UNKNOWN, tell}

#define RIFF_FORM_MASK "\xFF\xFF\xFF\xFF\0\0\0\0\xFF\xFF\xFF\xFF" /* "RIFF", any size, the form's name */
#define BZIP2_MASK "\xFF\xFF\xFF\0\xFF\xFF\xFF\xFF\xFF\xFF"       /* "BZh", any level, a block's mark */

/* **The order of the checks**, which is the order of the rows: the first
 * row that answers wins.
 *
 * 1. tar, alone and first. Its mark is at byte 257 and a tar *begins* with
 *    its first member's name, which can be any bytes at all, "PK\3\4" or
 *    "GIF89a" included; checked later, a tar could be taken for whatever
 *    its first file is called.
 * 2. Exact signatures at the start, three bytes or more. They cannot
 *    collide with one another, so their order among themselves is only by
 *    family. Containers that say more inside are asked (RIFF by its form's
 *    name, ZIP by its entries, EBML by its DocType, Ogg by its codec, ELF
 *    by its machine, "ftyp" by its brand); "ID3" and "OggS" are also asked
 *    because words can start with those letters.
 * 3. Formats whose signature is short or shared, each by a reader that
 *    checks the structure behind it: BMP ("BM"), icons (00 00 01 00),
 *    QuickTime atoms, transport streams (one 'G' per packet), H.264 start
 *    codes, MP3 frames. Icons come before H.264 because both start with
 *    zeros and a 1; MP3 frames come last of these because their mark is
 *    the weakest, eleven bits.
 * 4. The UTF-16 byte order marks: two bytes, after MP3 because FF FE is
 *    nearly a frame header, before text because UTF-16 is full of NULs.
 * 5. Text, last: it is a judgement on every byte of the buffer and would
 *    take "%PDF-1.7" or "GIF89a" and much of an SVG's first line for plain
 *    words. What text is written as (script, XML, SVG, HTML, JSON) is
 *    decided inside it, see `text`.
 *
 * What no row answers is FILEKIND_UNKNOWN: binary data. */
static const struct signature signatures[] = {
    EXACT(257, "ustar", FILEKIND_TAR),

    EXACT(0, "\x89PNG\r\n\x1A\n", FILEKIND_PNG),
    EXACT(0, "\xFF\xD8\xFF", FILEKIND_JPEG),
    EXACT(0, "GIF87a", FILEKIND_GIF),
    EXACT(0, "GIF89a", FILEKIND_GIF),
    EXACT(0, "II*\0", FILEKIND_TIFF),
    EXACT(0, "MM\0*", FILEKIND_TIFF),
    MASKED(0, "RIFF\0\0\0\0WEBP", RIFF_FORM_MASK, FILEKIND_WEBP),
    MASKED(0, "RIFF\0\0\0\0WAVE", RIFF_FORM_MASK, FILEKIND_WAV),
    MASKED(0, "RIFF\0\0\0\0AVI ", RIFF_FORM_MASK, FILEKIND_AVI),
    EXACT(0, "fLaC", FILEKIND_FLAC),
    EXACT(0, "MThd\0\0\0\6", FILEKIND_MIDI),
    ASKED(0, "OggS", ogg_codec),
    ASKED(0, "ID3", id3_tag),
    ASKED(4, "ftyp", mp4_brand),
    ASKED(0, "\x1A\x45\xDF\xA3", ebml_doctype),
    EXACT(0, "%PDF-", FILEKIND_PDF),
    ASKED(0, ZIP_ENTRY_SIGNATURE, zip_contents),
    EXACT(0, "PK\5\6", FILEKIND_ZIP), /* an archive of nothing: only its end record */
    EXACT(0, "\x1F\x8B\x08", FILEKIND_GZIP),
    MASKED(0, "BZh\0\x31\x41\x59\x26\x53\x59", BZIP2_MASK, FILEKIND_BZIP2),
    MASKED(0, "BZh\0\x17\x72\x45\x38\x50\x90", BZIP2_MASK, FILEKIND_BZIP2), /* nothing compressed: the end mark */
    EXACT(0, "\xFD" "7zXZ\0", FILEKIND_XZ),
    EXACT(0, "\x28\xB5\x2F\xFD", FILEKIND_ZSTD),
    EXACT(0, "7z\xBC\xAF\x27\x1C", FILEKIND_7Z),
    ASKED(0, "\x7F" "ELF", elf_machine),

    ASKED(0, "BM", bmp_header),
    ASKED(0, "\0\0\1\0", ico_directory),
    ALWAYS_ASKED(quicktime_atom),
    ALWAYS_ASKED(transport_stream),
    ASKED(0, "\0\0", h264_stream),
    ASKED(0, "\xFF", mp3_frames),

    ASKED(0, "\xFF\xFE", utf16_text),
    ASKED(0, "\xFE\xFF", utf16_text),

    ALWAYS_ASKED(text),
};

/* Whether a row's bytes are in the buffer where it says, all of them. */
static bool signature_is_there(struct bytes b, const struct signature *s) {
    if (!has(b, s->at, s->len)) {
        return false;
    }
    for (size_t i = 0; i < s->len; i++) {
        uint8_t mask = s->mask != NULL ? (uint8_t)s->mask[i] : 0xFF;
        if (((b.p[s->at + i] ^ (uint8_t)s->bytes[i]) & mask) != 0) {
            return false;
        }
    }
    return true;
}

enum filekind filekind_of(const uint8_t *bytes, size_t n) {
    struct bytes b = {bytes, n};
    if (bytes == NULL || n == 0) {
        return FILEKIND_EMPTY;
    }
    for (size_t i = 0; i < COUNT(signatures); i++) {
        if (signature_is_there(b, &signatures[i])) {
            enum filekind kind = signatures[i].tell != NULL ? signatures[i].tell(b) : signatures[i].kind;
            if (kind != FILEKIND_UNKNOWN) {
                return kind;
            }
        }
    }
    return FILEKIND_UNKNOWN;
}

/* ── what a kind is called ───────────────────────────────────────────────── */

/* Each kind's words for Details and its family, by the kind's number. */
static const struct {
    const char *text;
    enum filekind_family family;
} kinds[FILEKIND_COUNT] = {
    [FILEKIND_UNKNOWN] = {"unknown data", FILEKIND_FAMILY_OTHER},
    [FILEKIND_EMPTY] = {"empty file", FILEKIND_FAMILY_OTHER},
    [FILEKIND_PNG] = {"PNG picture", FILEKIND_FAMILY_PICTURE},
    [FILEKIND_JPEG] = {"JPEG picture", FILEKIND_FAMILY_PICTURE},
    [FILEKIND_GIF] = {"GIF picture", FILEKIND_FAMILY_PICTURE},
    [FILEKIND_BMP] = {"BMP picture", FILEKIND_FAMILY_PICTURE},
    [FILEKIND_WEBP] = {"WebP picture", FILEKIND_FAMILY_PICTURE},
    [FILEKIND_TIFF] = {"TIFF picture", FILEKIND_FAMILY_PICTURE},
    [FILEKIND_SVG] = {"SVG drawing", FILEKIND_FAMILY_PICTURE},
    [FILEKIND_ICO] = {"Windows icon", FILEKIND_FAMILY_PICTURE},
    [FILEKIND_WAV] = {"WAV sound", FILEKIND_FAMILY_SOUND},
    [FILEKIND_MP3] = {"MP3 sound", FILEKIND_FAMILY_SOUND},
    [FILEKIND_FLAC] = {"FLAC sound", FILEKIND_FAMILY_SOUND},
    [FILEKIND_OGG] = {"Ogg media", FILEKIND_FAMILY_SOUND},
    [FILEKIND_OGG_VORBIS] = {"Ogg Vorbis sound", FILEKIND_FAMILY_SOUND},
    [FILEKIND_OGG_OPUS] = {"Ogg Opus sound", FILEKIND_FAMILY_SOUND},
    [FILEKIND_MIDI] = {"MIDI music", FILEKIND_FAMILY_SOUND},
    [FILEKIND_MP4] = {"MPEG-4 film", FILEKIND_FAMILY_FILM},
    [FILEKIND_M4A] = {"MPEG-4 sound", FILEKIND_FAMILY_SOUND},
    [FILEKIND_MOV] = {"QuickTime film", FILEKIND_FAMILY_FILM},
    [FILEKIND_MATROSKA] = {"Matroska film", FILEKIND_FAMILY_FILM},
    [FILEKIND_WEBM] = {"WebM film", FILEKIND_FAMILY_FILM},
    [FILEKIND_AVI] = {"AVI film", FILEKIND_FAMILY_FILM},
    [FILEKIND_MPEG_TS] = {"MPEG transport stream", FILEKIND_FAMILY_FILM},
    [FILEKIND_H264] = {"H.264 video stream", FILEKIND_FAMILY_FILM},
    [FILEKIND_PDF] = {"PDF document", FILEKIND_FAMILY_DOCUMENT},
    [FILEKIND_ZIP] = {"ZIP archive", FILEKIND_FAMILY_ARCHIVE},
    [FILEKIND_ODF] = {"OpenDocument document", FILEKIND_FAMILY_DOCUMENT},
    [FILEKIND_OOXML] = {"Office Open XML document", FILEKIND_FAMILY_DOCUMENT},
    [FILEKIND_EPUB] = {"EPUB book", FILEKIND_FAMILY_DOCUMENT},
    [FILEKIND_JAR] = {"Java archive", FILEKIND_FAMILY_ARCHIVE},
    [FILEKIND_GZIP] = {"gzip compressed data", FILEKIND_FAMILY_ARCHIVE},
    [FILEKIND_BZIP2] = {"bzip2 compressed data", FILEKIND_FAMILY_ARCHIVE},
    [FILEKIND_XZ] = {"xz compressed data", FILEKIND_FAMILY_ARCHIVE},
    [FILEKIND_ZSTD] = {"Zstandard compressed data", FILEKIND_FAMILY_ARCHIVE},
    [FILEKIND_7Z] = {"7-Zip archive", FILEKIND_FAMILY_ARCHIVE},
    [FILEKIND_TAR] = {"tar archive", FILEKIND_FAMILY_ARCHIVE},
    [FILEKIND_ELF_RISCV64] = {"RISC-V 64-bit program", FILEKIND_FAMILY_PROGRAM},
    [FILEKIND_ELF_RISCV32] = {"RISC-V 32-bit program", FILEKIND_FAMILY_PROGRAM},
    [FILEKIND_ELF_X86_64] = {"x86 64-bit program", FILEKIND_FAMILY_PROGRAM},
    [FILEKIND_ELF_AARCH64] = {"ARM 64-bit program", FILEKIND_FAMILY_PROGRAM},
    [FILEKIND_ELF_ARM] = {"ARM 32-bit program", FILEKIND_FAMILY_PROGRAM},
    [FILEKIND_ELF_X86] = {"x86 32-bit program", FILEKIND_FAMILY_PROGRAM},
    [FILEKIND_ELF_OTHER] = {"program for another machine", FILEKIND_FAMILY_PROGRAM},
    [FILEKIND_SCRIPT_SHELL] = {"shell script", FILEKIND_FAMILY_SCRIPT},
    [FILEKIND_SCRIPT_PYTHON] = {"Python script", FILEKIND_FAMILY_SCRIPT},
    [FILEKIND_SCRIPT_PERL] = {"Perl script", FILEKIND_FAMILY_SCRIPT},
    [FILEKIND_SCRIPT_RUBY] = {"Ruby script", FILEKIND_FAMILY_SCRIPT},
    [FILEKIND_SCRIPT_NODE] = {"JavaScript script", FILEKIND_FAMILY_SCRIPT},
    [FILEKIND_SCRIPT_LUA] = {"Lua script", FILEKIND_FAMILY_SCRIPT},
    [FILEKIND_SCRIPT_OTHER] = {"script", FILEKIND_FAMILY_SCRIPT},
    [FILEKIND_HTML] = {"HTML page", FILEKIND_FAMILY_TEXT},
    [FILEKIND_XML] = {"XML document", FILEKIND_FAMILY_TEXT},
    [FILEKIND_JSON] = {"JSON data", FILEKIND_FAMILY_TEXT},
    [FILEKIND_TEXT_UTF8] = {"UTF-8 text", FILEKIND_FAMILY_TEXT},
    [FILEKIND_TEXT_UTF16] = {"UTF-16 text", FILEKIND_FAMILY_TEXT},
    [FILEKIND_TEXT_ASCII] = {"plain text", FILEKIND_FAMILY_TEXT},
};

/* Whether a number is one of the kinds (an enum can be handed anything). */
static bool is_kind(enum filekind kind) {
    return (unsigned)kind < FILEKIND_COUNT;
}

const char *filekind_text(enum filekind kind) {
    return kinds[is_kind(kind) ? kind : FILEKIND_UNKNOWN].text;
}

enum filekind_family filekind_family_of(enum filekind kind) {
    return kinds[is_kind(kind) ? kind : FILEKIND_UNKNOWN].family;
}
