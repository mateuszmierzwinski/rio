// SPDX-License-Identifier: MIT
//
// PPM output, checksums and timing for the GPU test ladder (harness.h). Pure
// functions over memory and stdio; nothing here touches Vulkan.
#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <time.h>

#include "harness.h"

// GH_PPM_ROW_MAX bounds one RGB row on the stack: 16384 pixels, far past the
// largest ladder image (1920 wide); a wider image is refused, not truncated.
#define GH_PPM_ROW_MAX (16384u * 3u)

// rgba_row_to_rgb copies one row's RGB bytes, dropping alpha.
static void rgba_row_to_rgb(uint8_t *rgb, const uint8_t *rgba, uint32_t width)
{
	for (uint32_t x = 0; x < width; x++) {
		rgb[3u * x + 0u] = rgba[4u * x + 0u];
		rgb[3u * x + 1u] = rgba[4u * x + 1u];
		rgb[3u * x + 2u] = rgba[4u * x + 2u];
	}
}

// ppm_shape_ok refuses an image the writer cannot represent faithfully: an
// empty one, one wider than a row buffer, or rows shorter than their pixels.
static int ppm_shape_ok(uint32_t width, uint32_t height, size_t row_bytes)
{
	if (width == 0 || height == 0 || (size_t)width * 3u > GH_PPM_ROW_MAX)
		return 0;
	return row_bytes >= (size_t)width * 4u;
}

int gh_ppm_write(FILE *out, uint32_t width, uint32_t height, size_t row_bytes,
		 const uint8_t *rgba)
{
	uint8_t rgb[GH_PPM_ROW_MAX];

	if (!out || !rgba || !ppm_shape_ok(width, height, row_bytes)) {
		errno = EINVAL;
		return -1;
	}
	if (fprintf(out, "P6\n%u %u\n255\n", width, height) < 0)
		return -1;
	for (uint32_t y = 0; y < height; y++) {
		rgba_row_to_rgb(rgb, rgba + (size_t)y * row_bytes, width);
		if (fwrite(rgb, 3u, width, out) != width)
			return -1;
	}
	return fflush(out) == 0 ? 0 : -1;
}

int gh_ppm_save(const char *path, uint32_t width, uint32_t height,
		size_t row_bytes, const uint8_t *rgba)
{
	FILE *f = fopen(path, "wb");
	int rc;

	if (!f)
		return -1;
	rc = gh_ppm_write(f, width, height, row_bytes, rgba);
	if (fclose(f) != 0)
		rc = -1;
	return rc;
}

uint64_t gh_fnv1a64(uint64_t seed, const void *data, size_t len)
{
	const uint8_t *p = data;
	uint64_t h = seed;

	for (size_t i = 0; i < len; i++) {
		h ^= p[i];
		h *= 0x100000001b3ULL;  // the FNV 64-bit prime
	}
	return h;
}

// hash_u32_le folds a 32-bit value into h as four little-endian bytes, so the
// checksum does not depend on the host's byte order.
static uint64_t hash_u32_le(uint64_t h, uint32_t v)
{
	const uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8),
			      (uint8_t)(v >> 16), (uint8_t)(v >> 24)};

	return gh_fnv1a64(h, b, sizeof b);
}

uint64_t gh_image_checksum(uint32_t width, uint32_t height,
			   uint32_t bytes_per_pixel, size_t row_bytes,
			   const uint8_t *pixels)
{
	size_t row = (size_t)width * bytes_per_pixel;
	uint64_t h = hash_u32_le(GH_FNV_OFFSET, width);

	h = hash_u32_le(h, height);
	h = hash_u32_le(h, bytes_per_pixel);
	if (!pixels || row_bytes < row)
		return h;
	for (uint32_t y = 0; y < height; y++)
		h = gh_fnv1a64(h, pixels + (size_t)y * row_bytes, row);
	return h;
}

void gh_checksum_hex(uint64_t sum, char out[17])
{
	static const char digits[] = "0123456789abcdef";

	for (int i = 15; i >= 0; i--) {
		out[i] = digits[sum & 0xfu];
		sum >>= 4;
	}
	out[16] = '\0';
}

double gh_now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}

double gh_elapsed_ms(double start)
{
	return gh_now_ms() - start;
}
