// SPDX-License-Identifier: MIT
//
// T2 (plan A7.4, D2.2): allocate a buffer, map it, write it, read it back.
// The pattern is a multiplicative hash of the index, so a stuck bit, a
// wrong offset or a page read twice all differ; every word is compared.
#include <string.h>

#include "ladder.h"

// T2_WORDS is 1 MiB of 32-bit words: several pages, so a mapping that is
// right for one page and wrong for the next is caught.
#define T2_WORDS (256u * 1024u)

// pattern is word i's value.
static uint32_t pattern(uint32_t i) { return i * 2654435761u + 0x9e3779b9u; }

// write_and_verify fills b with the pattern, flushes, invalidates, and counts
// the words that read back different.
static uint32_t write_and_verify(struct gh_vk *ctx, struct gh_buffer *b)
{
	uint32_t *w = b->map, bad = 0;

	for (uint32_t i = 0; i < T2_WORDS; i++)
		w[i] = pattern(i);
	if (gh_buffer_flush(ctx, b) != VK_SUCCESS || gh_buffer_invalidate(ctx, b) != VK_SUCCESS)
		return T2_WORDS;
	for (uint32_t i = 0; i < T2_WORDS; i++)
		bad += w[i] != pattern(i);
	return bad;
}

// body runs T2 on ctx.
static int body(struct gh_vk *ctx, uint64_t *checksum, const char **detail)
{
	struct gh_buffer b;
	uint32_t bad;

	if (gh_buffer_create(ctx, T2_WORDS * 4u, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, &b) != VK_SUCCESS) {
		*detail = "buffer create/bind/map failed";
		return 0;
	}
	bad = write_and_verify(ctx, &b);
	*checksum = gh_fnv1a64(GH_FNV_OFFSET, b.map, T2_WORDS * 4u);
	gh_buffer_destroy(ctx, &b);
	if (bad) {
		*detail = "read back differs from what was written";
		return 0;
	}
	return 1;
}

int main(void)
{
	return gh_ladder_main("T2", body);
}
