/* The hibernation codec's decompressor, fuzzed: any bytes are a block, held
 * against an output size taken from the first two bytes. The input and the
 * output are buffers of exactly their size, so a read or write past either is
 * a redzone hit. A block that decodes is compressed again and must come back
 * the same, which fuzzes the compressor over whatever the decoder makes. */
#include <stdlib.h>
#include <string.h>

#include "core/lzblock.h"
#include "fuzz.h"

#define MAX_OUT 65536u

static uint32_t table[LZB_TABLE_ENTRIES];

/* What decoded, packed and unpacked again: it must come back the same. */
static void round_trip(const uint8_t *plain, size_t n) {
    size_t cap = LZB_BOUND(n);
    uint8_t *packed = malloc(cap);
    uint8_t *back = malloc(n == 0u ? 1u : n);
    size_t got = packed != NULL ? lzb_compress(plain, n, packed, cap, table) : 0u;
    if (packed != NULL && back != NULL &&
        (got == 0u || lzb_decompress(packed, got, back, n) != 0 || memcmp(back, plain, n) != 0)) {
        abort();
    }
    free(packed);
    free(back);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    size_t want, n;
    uint8_t *in, *out;
    if (size < 2u) {
        return 0;
    }
    want = ((size_t)data[0] | (size_t)data[1] << 8) % MAX_OUT;
    n = size - 2u;
    in = malloc(n == 0u ? 1u : n);
    out = malloc(want == 0u ? 1u : want);
    if (in != NULL && out != NULL) {
        memcpy(in, data + 2, n);
        if (lzb_decompress(in, n, out, want) == 0) {
            round_trip(out, want);
        }
    }
    free(in);
    free(out);
    return 0;
}
