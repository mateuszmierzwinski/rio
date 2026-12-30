// SPDX-License-Identifier: MIT
//
// vpucopy — a frame of the video unit read by a processor (2026-12-27): the
// test of VPU_IOC_FRAME_AT and of mapping /dev/video-decoder, which is how
// a program that cannot draw with the GPU itself (Firefox's decoder process)
// gets its frames.
//
//   vpucopy <raw H.264 file (Annex B)> [frame number, 30 without] [-ppm file] [-time n] [-order n]
//
// Feeds the stream a picture a write, maps the frames' memory, copies the
// numbered frame out and gives it back; says the frame's size, a checksum of
// the copy and, with -ppm, writes it as a picture (BT.709, limited range).
// With -time n it copies n further frames and says how long a copy takes.
// Exit 0 when a frame was copied and is not one flat grey.
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

/* kernel/src/kernel/vpu_node.h */
struct vpu_frame_info {
	uint32_t index, width, height, stride, rate_num, rate_den, ended, reserved;
};
struct vpu_frame_at {
	uint32_t index, chroma_at, bytes, reserved;
	uint64_t offset;
};
#define VPU_IOC_NEXT 0x80205601u
#define VPU_IOC_DROP 0x40045603u
#define VPU_IOC_END 0x00005604u
#define VPU_IOC_FRAME_AT 0xc0185606u
#define FRAMES_MOST 32u

static int device = -1;
static const uint8_t *film;
static size_t film_bytes, film_at;
static const uint8_t *frames; /* the device's mapping */
static size_t frames_bytes;

/* Where the picture that begins at `from` ends (tests/gpu/gl/vpuframe.c). */
static size_t picture_end(size_t from)
{
	int sliced = 0;
	for (size_t p = from; p + 4 < film_bytes; p++) {
		unsigned type;
		if (film[p] != 0 || film[p + 1] != 0 || film[p + 2] != 1)
			continue;
		type = film[p + 3] & 0x1fu;
		if (sliced && (type == 6 || (type >= 7 && type <= 9) || ((type == 1 || type == 5) && (film[p + 4] & 0x80u))))
			return p > from && film[p - 1] == 0 ? p - 1 : p;
		sliced |= type == 1 || type == 5;
	}
	return film_bytes;
}

/* 1: a picture went in; 0: no room; -1: the film is over. */
static int feed(void)
{
	size_t end;
	if (film_at >= film_bytes) {
		(void)ioctl(device, VPU_IOC_END);
		return -1;
	}
	end = picture_end(film_at);
	if (write(device, film + film_at, end - film_at) <= 0)
		return 0;
	film_at = end;
	return 1;
}

static int next_frame(struct vpu_frame_info *info)
{
	static int over;
	for (int tries = 0; tries < 20000; tries++) {
		int fed = 1;
		while (!over && fed > 0) {
			fed = feed();
			over = fed < 0;
		}
		if (ioctl(device, VPU_IOC_NEXT, info) == 0)
			return info->ended ? -1 : 0;
		if (errno != EAGAIN)
			return -1;
	}
	return -1;
}

static double now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* The frame copied into `to` (its `bytes`) and given back; the mapping is made at the first. */
static int copy_out(const struct vpu_frame_info *info, uint8_t **to, struct vpu_frame_at *at)
{
	uint32_t index = info->index;
	at->index = index;
	if (ioctl(device, VPU_IOC_FRAME_AT, at) != 0)
		return -1;
	for (unsigned count = FRAMES_MOST; frames == NULL && count > 0; count--) { /* as many frames as the unit has */
		void *map = mmap(NULL, (size_t)at->bytes * count, PROT_READ, MAP_SHARED, device, 0);
		if (map != MAP_FAILED)
			frames = map, frames_bytes = (size_t)at->bytes * count;
	}
	if (frames == NULL)
		return -1;
	if (at->offset + at->bytes > frames_bytes)
		return -1;
	*to = *to != NULL ? *to : malloc(at->bytes);
	if (*to == NULL)
		return -1;
	memcpy(*to, frames + at->offset, at->bytes);
	return ioctl(device, VPU_IOC_DROP, &index);
}

static uint8_t clamp(int v)
{
	return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static void write_ppm(const char *path, const uint8_t *nv12, const struct vpu_frame_info *info, uint32_t chroma_at)
{
	FILE *f = fopen(path, "wb");
	if (f == NULL)
		return;
	fprintf(f, "P6\n%u %u\n255\n", info->width, info->height);
	for (uint32_t y = 0; y < info->height; y++) {
		for (uint32_t x = 0; x < info->width; x++) {
			int l = 298 * (nv12[y * info->stride + x] - 16);
			const uint8_t *c = nv12 + chroma_at + (y / 2) * info->stride + (x & ~1u);
			int u = c[0] - 128, v = c[1] - 128;
			uint8_t rgb[3] = {clamp((l + 459 * v + 128) >> 8), clamp((l - 55 * u - 136 * v + 128) >> 8),
					  clamp((l + 541 * u + 128) >> 8)};
			fwrite(rgb, 1, 3, f);
		}
	}
	fclose(f);
}

/* The number a frame of the bars film carries (tests/video/barsample.c): sixteen bars across, bit 0 at the left. */
static long bars_number(const struct vpu_frame_info *info, const struct vpu_frame_at *at)
{
	const uint8_t *row = frames + at->offset + (size_t)(info->height / 2u) * info->stride;
	long n = 0;
	for (uint32_t b = 0; b < 16u; b++)
		n |= (long)(row[(2u * b + 1u) * info->width / 32u] > 110) << b;
	return n;
}

/* **The unit's frames come in the order they are shown** (2026-12-29: a
 * film was seen stepping back a frame on the screen): `count` frames of the
 * bars film are taken one after another, each given back at once, and every
 * one that does not carry the number after the one before is said. How many
 * were out of place. */
static int check_the_order(int count)
{
	struct vpu_frame_info info = {0};
	struct vpu_frame_at at = {0};
	uint8_t *first = NULL;
	long last = -1;
	int wrong = 0, done = 0;
	for (; done < count && next_frame(&info) == 0; done++) {
		uint32_t index = info.index;
		long n;
		at.index = index;
		if (frames == NULL ? copy_out(&info, &first, &at) != 0 : ioctl(device, VPU_IOC_FRAME_AT, &at) != 0)
			break;
		n = bars_number(&info, &at);
		if (n != last + 1) {
			printf("vpucopy: frame %d carries %ld after %ld (buffer %u)\n", done, n, last, index);
			wrong++;
		}
		last = n;
		(void)ioctl(device, VPU_IOC_DROP, &index); /* a second time after copy_out's is refused, and that is all */
	}
	printf("vpucopy: %d frames in the unit's order, %d out of place\n", done, wrong);
	return wrong;
}

static int map_the_film(const char *path)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	off_t size = fd >= 0 ? lseek(fd, 0, SEEK_END) : -1;
	void *map = size > 0 ? mmap(NULL, (size_t)size, PROT_READ, MAP_PRIVATE, fd, 0) : MAP_FAILED;
	if (fd >= 0)
		close(fd);
	film = map, film_bytes = map != MAP_FAILED ? (size_t)size : 0u;
	return map != MAP_FAILED ? 0 : -1;
}

int main(int argc, char **argv)
{
	struct vpu_frame_info info = {0};
	struct vpu_frame_at at = {0};
	const char *ppm = NULL;
	uint8_t *copy = NULL;
	uint32_t sum = 0, flat = 1;
	int wanted = 30, timed = 0, rc = 0, order = 0;
	for (int i = 2; i < argc; i++) {
		if (strcmp(argv[i], "-ppm") == 0 && i + 1 < argc)
			ppm = argv[++i];
		else if (strcmp(argv[i], "-time") == 0 && i + 1 < argc)
			timed = atoi(argv[++i]);
		else if (strcmp(argv[i], "-order") == 0 && i + 1 < argc)
			order = atoi(argv[++i]);
		else
			wanted = atoi(argv[i]);
	}
	device = open("/dev/video-decoder", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (argc < 2 || device < 0 || map_the_film(argv[1]) != 0) {
		fprintf(stderr, "vpucopy <raw H.264 file> [frame] [-ppm file] [-time n]: %s\n", strerror(errno));
		return 2;
	}
	if (order > 0)
		return check_the_order(order) == 0 ? 0 : 1;
	for (int n = 0; n <= wanted && rc == 0; n++) {
		uint32_t index;
		rc = next_frame(&info);
		index = info.index;
		if (rc == 0 && n < wanted)
			(void)ioctl(device, VPU_IOC_DROP, &index);
	}
	if (rc != 0 || copy_out(&info, &copy, &at) != 0) {
		fprintf(stderr, "vpucopy: no frame %d: %s\n", wanted, strerror(errno));
		return 1;
	}
	for (uint32_t i = 0; i < at.bytes; i++) {
		sum = sum * 31u + copy[i];
		flat &= copy[i] == copy[0];
	}
	printf("vpucopy: frame %d is %ux%u, rows of %u, %u bytes at %llu, chroma at %u; checksum %08x\n", wanted, info.width,
	       info.height, info.stride, at.bytes, (unsigned long long)at.offset, at.chroma_at, sum);
	if (ppm != NULL)
		write_ppm(ppm, copy, &info, at.chroma_at);
	if (timed > 0) {
		double from = now(), copying = 0;
		int done = 0;
		for (; done < timed && next_frame(&info) == 0; done++) {
			double t = now();
			if (copy_out(&info, &copy, &at) != 0)
				break;
			copying += now() - t;
		}
		printf("vpucopy: %d frames decoded and copied in %.2f s (%.1f a second); a copy %.2f ms\n", done, now() - from,
		       done / (now() - from), done > 0 ? copying * 1e3 / done : 0.0);
	}
	return flat ? 1 : 0;
}
