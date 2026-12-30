/* rimg — see rimg.h. */
#include "rimg.h"

#include <stdlib.h>
#include <string.h>

#include "png.h"

#define ENCODING_RAW 0u
#define ENCODING_RUNS 1u
#define FLAG_VISIBLE 1u
#define LITERALS_MAX 128u
#define RUN_BYTES 5u /* a control byte and one pixel */

/* One layer entry as the file has it. */
struct entry {
    uint32_t opacity, blend, flags, encoding;
    uint64_t offset, length;
};

static const char magic[4] = {'R', 'I', 'M', 'G'};

static uint32_t get32(const uint8_t *at) {
    return (uint32_t)at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 | (uint32_t)at[3] << 24;
}

static uint64_t get64(const uint8_t *at) {
    return (uint64_t)get32(at) | (uint64_t)get32(at + 4) << 32;
}

static void put32(uint8_t *at, uint32_t value) {
    at[0] = (uint8_t)value, at[1] = (uint8_t)(value >> 8), at[2] = (uint8_t)(value >> 16), at[3] = (uint8_t)(value >> 24);
}

static void put64(uint8_t *at, uint64_t value) {
    put32(at, (uint32_t)value), put32(at + 4, (uint32_t)(value >> 32));
}

bool rimg_is(const uint8_t *bytes, size_t n) {
    return n >= sizeof magic && memcmp(bytes, magic, sizeof magic) == 0;
}

const char *rimg_error_text(enum rimg_error error) {
    static const char *const texts[RIMG_ERRORS] = {
        [RIMG_OK] = "",
        [RIMG_TRUNCATED] = "The file is cut short.",
        [RIMG_NOT_RIMG] = "Not an image editor's file.",
        [RIMG_VERSION_NEW] = "The file is of a newer version than this program knows.",
        [RIMG_TOO_LARGE] = "The picture in the file is larger than the limits.",
        [RIMG_DAMAGED] = "The file is damaged.",
        [RIMG_NO_MEMORY] = "No memory for the picture.",
    };
    return (unsigned)error < RIMG_ERRORS ? texts[error] : "";
}

/* ── writing ───────────────────────────────────────────────────────────── */

/* How many pixels from `i` on are the same as the one there, RIMG_RUN_MAX at the most. */
static size_t run_at(const uint32_t *px, size_t i, size_t n) {
    size_t same = 1;
    while (i + same < n && same < RIMG_RUN_MAX && px[i + same] == px[i]) {
        same++;
    }
    return same;
}

/* How many pixels from `i` on go as they are: up to where two alike begin, LITERALS_MAX at the most. */
static size_t literals_at(const uint32_t *px, size_t i, size_t n) {
    size_t count = 1;
    while (i + count < n && count < LITERALS_MAX && (i + count + 1u >= n || px[i + count] != px[i + count + 1u])) {
        count++;
    }
    return count;
}

/* `n` pixels packed as runs at `out`, which has room for 5 bytes a pixel; how many bytes they took. */
static size_t pack_runs(const uint32_t *px, size_t n, uint8_t *out) {
    size_t at = 0;
    for (size_t i = 0; i < n;) {
        size_t same = run_at(px, i, n), count = same >= 2u ? 1u : literals_at(px, i, n);
        out[at++] = same >= 2u ? (uint8_t)(same + 126u) : (uint8_t)(count - 1u);
        for (size_t k = 0; k < count; k++, at += 4u) {
            put32(out + at, px[i + k]);
        }
        i += same >= 2u ? same : count;
    }
    return at;
}

/* A layer's pixels put at `out` in whichever encoding is shorter; the length, and the encoding in *encoding. */
static size_t put_pixels(const uint32_t *px, size_t n, uint8_t *out, uint32_t *encoding) {
    size_t packed = pack_runs(px, n, out);
    *encoding = ENCODING_RUNS;
    if (packed < n * 4u) {
        return packed;
    }
    *encoding = ENCODING_RAW;
    for (size_t i = 0; i < n; i++) {
        put32(out + i * 4u, px[i]);
    }
    return n * 4u;
}

static void put_entry(uint8_t *at, const struct layer *l, const struct entry *e) {
    memset(at, 0, RIMG_ENTRY);
    put32(at, l->opacity), put32(at + 4, l->blend);
    put32(at + 8, l->visible ? FLAG_VISIBLE : 0), put32(at + 12, e->encoding);
    put64(at + 16, e->offset), put64(at + 24, e->length);
    memcpy(at + 32, l->name, strnlen(l->name, LAYER_NAME - 1u));
}

/* The header without its check sum. */
static void put_header(uint8_t *at, const struct document *d) {
    memset(at, 0, RIMG_HEADER);
    memcpy(at, magic, sizeof magic);
    put32(at + 4, RIMG_VERSION);
    put32(at + 8, (uint32_t)d->width), put32(at + 12, (uint32_t)d->height);
    put32(at + 16, d->count), put32(at + 20, d->active);
}

/* The check sum over the header's first 28 bytes and `layers` entries after it. */
static uint32_t check_sum(const uint8_t *file, uint32_t layers) {
    uint32_t crc = png_crc32(0, file, RIMG_HEADER - 4u);
    return png_crc32(crc, file + RIMG_HEADER, (size_t)layers * RIMG_ENTRY);
}

/* The whole file put at `file`, which has room for every layer at its worst; its length. */
static size_t put_file(uint8_t *file, const struct document *d) {
    size_t at = RIMG_HEADER + (size_t)d->count * RIMG_ENTRY;
    put_header(file, d);
    for (uint32_t i = 0; i < d->count; i++) {
        struct entry e = {.offset = at};
        e.length = put_pixels(d->layer[i].px, doc_pixels(d), file + at, &e.encoding);
        put_entry(file + RIMG_HEADER + (size_t)i * RIMG_ENTRY, &d->layer[i], &e);
        at += (size_t)e.length;
    }
    put32(file + RIMG_HEADER - 4u, check_sum(file, d->count));
    return at;
}

uint8_t *rimg_encode(const struct document *d, size_t *n) {
    size_t worst = RIMG_HEADER + (size_t)d->count * (RIMG_ENTRY + doc_pixels(d) * RUN_BYTES);
    uint8_t *file, *fitted;
    *n = 0;
    if (d->count == 0 || d->active >= d->count || !doc_size_allowed(d->width, d->height, d->count)) {
        return NULL;
    }
    file = malloc(worst);
    if (file == NULL) {
        return NULL;
    }
    *n = put_file(file, d);
    fitted = realloc(file, *n);
    return fitted != NULL ? fitted : file;
}

/* ── reading ───────────────────────────────────────────────────────────── */

/* The header's own claims checked; the document given its size when they hold. */
static enum rimg_error take_header(const uint8_t *bytes, size_t n, struct document *d, uint32_t *layers) {
    uint32_t width, height;
    if (!rimg_is(bytes, n)) {
        return n != 0 && n < sizeof magic && memcmp(bytes, magic, n) == 0 ? RIMG_TRUNCATED : RIMG_NOT_RIMG;
    }
    if (n < RIMG_HEADER) {
        return RIMG_TRUNCATED;
    }
    if (get32(bytes + 4) != RIMG_VERSION) {
        return RIMG_VERSION_NEW;
    }
    width = get32(bytes + 8), height = get32(bytes + 12), *layers = get32(bytes + 16);
    if (width > DOC_SIDE_MAX || height > DOC_SIDE_MAX || *layers == 0 || *layers > DOC_LAYERS_MAX ||
        !doc_size_allowed((int32_t)width, (int32_t)height, *layers)) {
        return RIMG_TOO_LARGE;
    }
    if (get32(bytes + 20) >= *layers || get32(bytes + 24) != 0) {
        return RIMG_DAMAGED;
    }
    (void)doc_begin(d, (int32_t)width, (int32_t)height);
    return RIMG_OK;
}

/* Whether an entry's pixels lie wholly in the file after the entries, and are of a length their encoding can have. */
static enum rimg_error check_entry(const struct entry *e, size_t n, size_t entries_end, size_t pixels) {
    uint64_t least = e->encoding == ENCODING_RAW ? (uint64_t)pixels * 4u
                                                 : ((uint64_t)pixels + RIMG_RUN_MAX - 1u) / RIMG_RUN_MAX * RUN_BYTES;
    uint64_t most = e->encoding == ENCODING_RAW ? least : (uint64_t)pixels * RUN_BYTES;
    if (e->opacity > LAYER_OPAQUE || e->blend >= BLENDS || (e->flags & ~FLAG_VISIBLE) != 0 || e->encoding > ENCODING_RUNS) {
        return RIMG_DAMAGED;
    }
    if (e->offset < entries_end || e->length < least || e->length > most) {
        return RIMG_DAMAGED;
    }
    return e->offset > n || e->length > n - e->offset ? RIMG_TRUNCATED : RIMG_OK;
}

/* Runs unpacked into exactly `pixels` pixels from exactly `length` bytes; false when they give more, fewer, or end mid-pixel. */
static bool unpack_runs(const uint8_t *in, size_t length, uint32_t *px, size_t pixels) {
    size_t at = 0, done = 0;
    while (at < length) {
        uint32_t control = in[at++];
        size_t count = control < 128u ? control + 1u : control - 126u, carried = control < 128u ? count : 1u;
        if (count > pixels - done || carried * 4u > length - at) {
            return false;
        }
        for (size_t k = 0; k < count; k++) {
            px[done + k] = get32(in + at + (control < 128u ? k * 4u : 0));
        }
        at += carried * 4u, done += count;
    }
    return done == pixels;
}

/* An entry's pixels decoded into a buffer of their own; NULL in *px with no memory. False for runs that cannot be. */
static bool take_pixels(const uint8_t *bytes, const struct entry *e, size_t pixels, uint32_t **px) {
    const uint8_t *in = bytes + (size_t)e->offset;
    *px = malloc(pixels * sizeof **px);
    if (*px == NULL) {
        return true;
    }
    if (e->encoding == ENCODING_RUNS) {
        return unpack_runs(in, (size_t)e->length, *px, pixels);
    }
    for (size_t i = 0; i < pixels; i++) {
        (*px)[i] = get32(in + i * 4u);
    }
    return true;
}

/* Layer `i` read from its entry and added on top of the document. */
static enum rimg_error take_layer(const uint8_t *bytes, size_t n, uint32_t layers, uint32_t i, struct document *d) {
    const uint8_t *at = bytes + RIMG_HEADER + (size_t)i * RIMG_ENTRY;
    struct entry e = {get32(at), get32(at + 4), get32(at + 8), get32(at + 12), get64(at + 16), get64(at + 24)};
    enum rimg_error error = check_entry(&e, n, RIMG_HEADER + (size_t)layers * RIMG_ENTRY, doc_pixels(d));
    char name[LAYER_NAME] = {0};
    uint32_t *px = NULL;
    if (error != RIMG_OK) {
        return error;
    }
    if (!take_pixels(bytes, &e, doc_pixels(d), &px)) {
        free(px);
        return RIMG_DAMAGED;
    }
    memcpy(name, at + 32, LAYER_NAME - 1u);
    if (px == NULL || !doc_insert(d, i, name, px)) {
        return RIMG_NO_MEMORY;
    }
    d->layer[i].opacity = e.opacity, d->layer[i].blend = e.blend, d->layer[i].visible = (e.flags & FLAG_VISIBLE) != 0;
    return RIMG_OK;
}

/* The entries and their pixels read, once the header held. */
static enum rimg_error take_layers(const uint8_t *bytes, size_t n, uint32_t layers, struct document *d) {
    enum rimg_error error = RIMG_OK;
    if (n < RIMG_HEADER + (size_t)layers * RIMG_ENTRY) {
        return RIMG_TRUNCATED;
    }
    if (get32(bytes + RIMG_HEADER - 4u) != check_sum(bytes, layers)) {
        return RIMG_DAMAGED;
    }
    for (uint32_t i = 0; error == RIMG_OK && i < layers; i++) {
        error = take_layer(bytes, n, layers, i, d);
    }
    d->active = get32(bytes + 20);
    return error;
}

enum rimg_error rimg_decode(const uint8_t *bytes, size_t n, struct document *d) {
    uint32_t layers = 0;
    enum rimg_error error;
    memset(d, 0, sizeof *d);
    error = take_header(bytes, n, d, &layers);
    if (error == RIMG_OK) {
        error = take_layers(bytes, n, layers, d);
    }
    if (error != RIMG_OK) {
        doc_end(d);
    }
    return error;
}
