// SPDX-License-Identifier: MIT
//
// Unit tests of the harness's pure parts: PPM output, checksums and timing.
// Expected values are computed independently (published FNV-1a vectors, PPM
// bytes written out by hand), never by calling the code under test.
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "harness.h"

static int failures;

#define CHECK(cond)                                                            \
	do {                                                                   \
		if (!(cond)) {                                                 \
			fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, \
				__LINE__, #cond);                              \
			failures++;                                            \
		}                                                              \
	} while (0)

// fnv_matches_published_vectors checks FNV-1a 64 against the reference test
// vectors (http://www.isthe.com/chongo/tech/comp/fnv/ — "", "a", "foobar").
static void fnv_matches_published_vectors(void)
{
	CHECK(gh_fnv1a64(GH_FNV_OFFSET, "", 0) == 0xcbf29ce484222325ULL);
	CHECK(gh_fnv1a64(GH_FNV_OFFSET, "a", 1) == 0xaf63dc4c8601ec8cULL);
	CHECK(gh_fnv1a64(GH_FNV_OFFSET, "foobar", 6) == 0x85944171f73967e8ULL);
}

// fnv_continues_across_calls: hashing in two pieces equals hashing at once.
static void fnv_continues_across_calls(void)
{
	uint64_t h = gh_fnv1a64(GH_FNV_OFFSET, "foo", 3);

	CHECK(gh_fnv1a64(h, "bar", 3) == 0x85944171f73967e8ULL);
}

// image_checksum_ignores_padding: the same 2x2 RGBA pixels at pitch 8 and 16
// hash the same; changing one padding byte changes nothing.
static void image_checksum_ignores_padding(void)
{
	uint8_t tight[16], padded[32];

	for (int i = 0; i < 16; i++)
		tight[i] = (uint8_t)(i * 7 + 1);
	memset(padded, 0xee, sizeof padded);
	memcpy(padded, tight, 8);
	memcpy(padded + 16, tight + 8, 8);
	CHECK(gh_image_checksum(2, 2, 4, 8, tight) ==
	      gh_image_checksum(2, 2, 4, 16, padded));
	padded[12] ^= 0xff;
	CHECK(gh_image_checksum(2, 2, 4, 8, tight) ==
	      gh_image_checksum(2, 2, 4, 16, padded));
}

// image_checksum_sees_pixels_and_shape: one pixel bit, or the same bytes as a
// different shape (4x1 vs 2x2), changes the checksum.
static void image_checksum_sees_pixels_and_shape(void)
{
	uint8_t px[16] = {0};
	uint64_t base = gh_image_checksum(2, 2, 4, 8, px);

	CHECK(gh_image_checksum(4, 1, 4, 16, px) != base);
	px[15] = 1;
	CHECK(gh_image_checksum(2, 2, 4, 8, px) != base);
}

// image_checksum_refuses_short_rows: rows shorter than width*bpp, or NULL
// pixels, hash only the shape — never read past the buffer.
static void image_checksum_refuses_short_rows(void)
{
	uint8_t px[8] = {1, 2, 3, 4, 5, 6, 7, 8};

	CHECK(gh_image_checksum(2, 2, 4, 4, px) ==
	      gh_image_checksum(2, 2, 4, 8, NULL));
}

// checksum_hex_is_16_lowercase_digits checks the formatting both ends.
static void checksum_hex_is_16_lowercase_digits(void)
{
	char s[17];

	gh_checksum_hex(0x85944171f73967e8ULL, s);
	CHECK(strcmp(s, "85944171f73967e8") == 0);
	gh_checksum_hex(0, s);
	CHECK(strcmp(s, "0000000000000000") == 0);
}

// ppm_bytes_are_p6_rgb writes a 2x1 RGBA image with row padding and compares
// with the bytes a P6 file must hold: header, then RGB with alpha dropped.
static void ppm_bytes_are_p6_rgb(void)
{
	const uint8_t rgba[12] = {255, 0, 0, 9, 0, 128, 255, 9, 0xaa, 0xaa, 0xaa, 0xaa};
	const char want[] = "P6\n2 1\n255\n\xff\x00\x00\x00\x80\xff";
	char *buf = NULL;
	size_t len = 0;
	FILE *f = open_memstream(&buf, &len);

	CHECK(f != NULL);
	CHECK(gh_ppm_write(f, 2, 1, 12, rgba) == 0);
	fclose(f);
	CHECK(len == sizeof want - 1);
	CHECK(buf && memcmp(buf, want, sizeof want - 1) == 0);
	free(buf);
}

// ppm_refuses_bad_shapes: empty, too wide, or short rows give -1 and EINVAL.
static void ppm_refuses_bad_shapes(void)
{
	uint8_t px[16] = {0};
	FILE *f = fopen("/dev/null", "wb");

	CHECK(gh_ppm_write(f, 0, 1, 16, px) == -1 && errno == EINVAL);
	CHECK(gh_ppm_write(f, 4, 1, 15, px) == -1 && errno == EINVAL);
	CHECK(gh_ppm_write(f, 20000, 1, 80000, px) == -1 && errno == EINVAL);
	CHECK(gh_ppm_write(f, 1, 1, 4, NULL) == -1 && errno == EINVAL);
	fclose(f);
}

// clock_moves_forward: the monotonic clock never runs backwards.
static void clock_moves_forward(void)
{
	double t0 = gh_now_ms();
	double t1 = gh_now_ms();

	CHECK(t1 >= t0);
	CHECK(gh_elapsed_ms(t0) >= 0.0);
}

// result_line_is_escaped_json: a device name with a quote, a backslash and a
// newline stays on one line and parses as the expected JSON text.
static void result_line_is_escaped_json(void)
{
	struct gh_result r = {.test = "T1", .pass = 1, .checksum = 0xabcULL, .ms = 1.5,
			      .device = "Dev \"x\"\\\n", .detail = ""};
	const char want[] = "{\"test\":\"T1\",\"pass\":true,\"skipped\":false,"
			    "\"checksum\":\"0000000000000abc\",\"ms\":1.500,"
			    "\"device\":\"Dev \\\"x\\\"\\\\\\u000a\",\"detail\":\"\"}\n";
	char *buf = NULL;
	size_t len = 0;
	FILE *f = open_memstream(&buf, &len);

	CHECK(gh_result_write(f, &r) == 0);
	fclose(f);
	CHECK(buf && strcmp(buf, want) == 0);
	if (buf && strcmp(buf, want) != 0)
		fprintf(stderr, "got  %s\nwant %s", buf, want);
	free(buf);
}

int main(void)
{
	result_line_is_escaped_json();
	fnv_matches_published_vectors();
	fnv_continues_across_calls();
	image_checksum_ignores_padding();
	image_checksum_sees_pixels_and_shape();
	image_checksum_refuses_short_rows();
	checksum_hex_is_16_lowercase_digits();
	ppm_bytes_are_p6_rgb();
	ppm_refuses_bad_shapes();
	clock_moves_forward();
	if (failures)
		fprintf(stderr, "%d check(s) failed\n", failures);
	return failures ? 1 : 0;
}
