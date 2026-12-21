/* The hibernation image's checks, fuzzed: the first page of input is the
 * header, the rest the frame table, held against the board's memory. Inputs
 * are copied into buffers of exactly their size, so a read past one is a
 * redzone hit. */
#include <stdlib.h>
#include <string.h>

#include "core/hibimage.h"
#include "fuzz.h"

static const struct hib_expect board = {
    .ram_base = 0x40000000ull,
    .ram_bytes = 8ull << 30,
    .firmware_end = 0x40200000ull,
    .file_bytes = 4ull << 30,
};

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    uint8_t *header = calloc(1, HIB_HEADER_BYTES);
    uint8_t *rest = NULL;
    size_t rest_bytes = size > HIB_HEADER_BYTES ? size - HIB_HEADER_BYTES : 0u;
    struct hib_header h;
    struct hib_expect want = board;
    if (header == NULL || (rest = malloc(rest_bytes == 0u ? 1u : rest_bytes)) == NULL) {
        free(header);
        return 0;
    }
    memcpy(header, data, size < HIB_HEADER_BYTES ? size : HIB_HEADER_BYTES);
    memcpy(rest, data + (size - rest_bytes), rest_bytes);
    hib_header_decode(header, &h); /* the fit checks then pass, so the layout and tables are reached */
    memcpy(want.build_id, h.build_id, HIB_BUILD_ID_BYTES);
    memcpy(want.volume_uuid, h.volume_uuid, HIB_UUID_BYTES);
    want.volume_log = h.volume_log;
    if (hib_header_check(header, &want, &h) == HIB_OK) {
        (void)hib_frames_check(rest, rest_bytes, &h, &want);
        (void)hib_chunks_check(rest, rest_bytes, &h);
    }
    free(rest);
    free(header);
    return 0;
}
