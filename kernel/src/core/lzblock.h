/* lzblock — compression in the LZ4 block format, our own code (plan S2.1,
 * docs/power/hibernate-plan.md §7).
 *
 * Pure, so it is host-tested and fuzzed. Written from the published
 * description of the format, not from the reference library (which is
 * BSD-2-Clause; this tree takes only MIT). A block is a run of sequences,
 * each a token (literal count high nibble, match length - 4 low nibble), the
 * literal count's extra bytes, the literals, a 16-bit little-endian offset
 * back into what was already produced, and the match length's extra bytes; a
 * count of 15 continues in bytes of 255 until one is smaller. The last
 * sequence is literals only, and the format keeps the last 5 bytes literal
 * and starts no match in the last 12.
 *
 * **The decompressor reads untrusted input** (a hibernation image is a file
 * anyone with root could have written): it never reads past `n` or writes
 * past `want`, whatever the bytes, and succeeds only when it produced exactly
 * `want` bytes.
 */
#ifndef MINIKERN_CORE_LZBLOCK_H
#define MINIKERN_CORE_LZBLOCK_H

#include <stddef.h>
#include <stdint.h>

/* The compressor's table of recent positions: the caller's memory, so that
 * nothing large lands on a kernel stack. 4096 entries, 16 KiB. */
#define LZB_TABLE_ENTRIES 4096u

/* The most a block of `n` bytes can grow to when nothing in it repeats. */
#define LZB_BOUND(n) ((n) + (n) / 255u + 16u)

/* Compresses src[0..n) into dst (cap bytes). Returns the compressed length,
 * or 0 when it does not fit in cap — the caller then keeps the bytes raw. */
size_t lzb_compress(const uint8_t *src, size_t n, uint8_t *dst, size_t cap, uint32_t table[LZB_TABLE_ENTRIES]);

/* Decompresses src[0..n) into dst, which must come out exactly `want`
 * bytes. 0 then; -1 for anything else: a truncated block, an offset of 0 or
 * before the start, a length past `want`, bytes left over or too few. */
int lzb_decompress(const uint8_t *src, size_t n, uint8_t *dst, size_t want);

#endif
