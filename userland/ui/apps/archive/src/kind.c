#include "kind.h"

#include <string.h>

#define TAR_MARK_AT 257u
#define LZMA_HEAD 13u
#define LZMA_PROPERTIES_MAX 224u       /* (4 x 5 + 4) x 9 + 8: the largest lc/lp/pb byte */
#define LZMA_DICTIONARY_MIN 4096u
#define LZMA_SIZE_MAX (1ull << 40)     /* 1 TiB: an unpacked size past it is taken for noise */

struct magic {
    enum archive_kind kind;
    size_t at;
    const char *bytes;
    size_t length;
};

static const struct magic magics[] = {
    {KIND_ZIP, 0, "PK\x03\x04", 4},         {KIND_ZIP, 0, "PK\x05\x06", 4}, /* the second: a zip with nothing in it */
    {KIND_7Z, 0, "7z\xbc\xaf\x27\x1c", 6},  {KIND_XZ, 0, "\xfd" "7zXZ\x00", 6},
    {KIND_BZIP2, 0, "BZh", 3},              {KIND_GZIP, 0, "\x1f\x8b", 2},
    {KIND_TAR, TAR_MARK_AT, "ustar", 5},
};

static const char *const labels[KIND_COUNT] = {"Unknown", "Zip", "7-Zip", "tar", "tar.gz", "tar.bz2", "tar.xz", "tar.lzma"};
static const char *const single_labels[KIND_COUNT] = {
    [KIND_GZIP] = "gzip-packed file", [KIND_BZIP2] = "bzip2-packed file", [KIND_XZ] = "xz-packed file", [KIND_LZMA] = "lzma-packed file",
};
static const char *const made_suffixes[] = {".zip", ".7z", ".tar", ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.lzma"};
static const char *const packer_suffixes[] = {".gz", ".bz2", ".xz", ".lzma"};
static const char *const archive_suffixes[] = {".tar.gz", ".tar.bz2", ".tar.xz", ".tar.lzma", ".tgz", ".tbz2", ".tbz",  ".txz",
                                               ".tlz",    ".zip",     ".7z",     ".tar",      ".gz",  ".bz2",  ".xz",   ".lzma"};

static uint64_t little_endian(const uint8_t *bytes, size_t n) {
    uint64_t value = 0;
    for (size_t i = n; i > 0; i--) {
        value = (value << 8) | bytes[i - 1u];
    }
    return value;
}

/* Whether a dictionary size is one an encoder writes: 2^n, or 2^n + 2^(n-1). */
static bool is_a_dictionary_size(uint32_t size) {
    uint32_t low = size & (~size + 1u), rest = size ^ low;
    return size >= LZMA_DICTIONARY_MIN && (rest == 0 || rest == low << 1);
}

/* An lzma-alone file has no mark, so its 13-byte header is weighed: a
 * properties byte that can be one, a dictionary size an encoder writes, and
 * an unpacked size that is unknown (all ones) or believable. */
static bool looks_like_lzma(const uint8_t *bytes, size_t n) {
    uint64_t unpacked;
    if (n < LZMA_HEAD || bytes[0] > LZMA_PROPERTIES_MAX) {
        return false;
    }
    unpacked = little_endian(bytes + 5, 8);
    return is_a_dictionary_size((uint32_t)little_endian(bytes + 1, 4)) && (unpacked == UINT64_MAX || unpacked < LZMA_SIZE_MAX);
}

enum archive_kind kind_of_bytes(const uint8_t *bytes, size_t n) {
    if (bytes == NULL) {
        return KIND_UNKNOWN;
    }
    for (size_t i = 0; i < sizeof magics / sizeof magics[0]; i++) {
        const struct magic *m = &magics[i];
        if (n >= m->at + m->length && memcmp(bytes + m->at, m->bytes, m->length) == 0) {
            return m->kind;
        }
    }
    return looks_like_lzma(bytes, n) ? KIND_LZMA : KIND_UNKNOWN;
}

bool kind_is_packer(enum archive_kind kind) {
    return kind == KIND_GZIP || kind == KIND_BZIP2 || kind == KIND_XZ || kind == KIND_LZMA;
}

const char *kind_label(enum archive_kind kind, bool single) {
    if ((unsigned)kind >= KIND_COUNT) {
        return labels[KIND_UNKNOWN];
    }
    return single && single_labels[kind] != NULL ? single_labels[kind] : labels[kind];
}

const char *kind_suffix_of_word(const char *word) {
    for (size_t i = 0; word != NULL && i < sizeof made_suffixes / sizeof made_suffixes[0]; i++) {
        if (strcmp(word, made_suffixes[i] + 1) == 0) {
            return made_suffixes[i];
        }
    }
    return NULL;
}

static char lower(char c) {
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

/* Whether `name` (of `length` bytes) ends in `suffix`, letters of either case, with something before it. */
static bool ends_in(const char *name, size_t length, const char *suffix) {
    size_t n = strlen(suffix);
    if (length <= n) {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (lower(name[length - n + i]) != suffix[i]) {
            return false;
        }
    }
    return true;
}

/* The length of the first of `suffixes` that `name` ends in, or 0. */
static size_t suffix_among(const char *name, const char *const *suffixes, size_t count) {
    size_t length = name != NULL ? strlen(name) : 0;
    for (size_t i = 0; i < count; i++) {
        if (ends_in(name, length, suffixes[i])) {
            return strlen(suffixes[i]);
        }
    }
    return 0;
}

size_t kind_suffix_length(const char *name) {
    return suffix_among(name, archive_suffixes, sizeof archive_suffixes / sizeof archive_suffixes[0]);
}

size_t kind_packer_suffix_length(const char *name) {
    return suffix_among(name, packer_suffixes, sizeof packer_suffixes / sizeof packer_suffixes[0]);
}
