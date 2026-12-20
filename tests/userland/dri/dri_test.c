// SPDX-License-Identifier: MIT
//
// C6.1, C6.2, C6.3, B4.2: the GPU's nodes and what every DRM device answers,
// asked as libdrm and Mesa ask (refs/linux-oracle): the nodes and /sys, the
// version and capabilities, and sync objects. Runs on Linux with this GPU as
// well, and there every answer must be the same.
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "tests/userland/check/check.h"

#define CARD "/dev/dri/card0"
#define RENDER "/dev/dri/renderD128"
#define UNUSED_DRM_REQUEST _IO('d', 0x3e) /* a hole in DRM's own numbers */

static long result(long rc)
{
	return rc == -1 ? -errno : rc;
}

static void check_listing(void)
{
	int card = 0, render = 0;
	DIR *d = opendir("/dev/dri");
	for (struct dirent *e; d != NULL && (e = readdir(d)) != NULL;) {
		card += strcmp(e->d_name, "card0") == 0 && e->d_type == DT_CHR;
		render += strcmp(e->d_name, "renderD128") == 0 && e->d_type == DT_CHR;
	}
	if (d != NULL) {
		closedir(d);
	}
	check_rc("card0-is-listed", card, 1);
	check_rc("renderD128-is-listed", render, 1);
}

static void check_node(const char *path, unsigned want)
{
	struct stat st = {0}, open_st = {0};
	int fd = open(path, O_RDWR | O_CLOEXEC), second = open(path, O_RDWR | O_CLOEXEC);
	struct pollfd p = {.fd = fd, .events = POLLIN};
	printf("# %s\n", path);
	check_rc("stat", result(stat(path, &st)), 0);
	check_that("character-device", S_ISCHR(st.st_mode), st.st_mode);
	check_that("number", major(st.st_rdev) == 226 && minor(st.st_rdev) == want, (long)st.st_rdev);
	check_that("opens", fd >= 0, result(fd));
	check_that("opens-again-beside-it", second >= 0 && second != fd, result(second));
	check_that("fstat-agrees", fstat(fd, &open_st) == 0 && open_st.st_rdev == st.st_rdev, (long)open_st.st_rdev);
	check_rc("unknown-drm-request", result(ioctl(fd, UNUSED_DRM_REQUEST, 0)), -EINVAL);
	check_rc("request-of-another-kind", result(ioctl(fd, _IO('R', 1), 0)), -ENOTTY);
	check_rc("no-event-waits", poll(&p, 1, 0), 0);
	check_rc("first-closes", result(close(fd)), 0);
	check_rc("second-outlives-it", result(ioctl(second, _IO('R', 1), 0)), -ENOTTY);
	close(second);
}

/* ── /sys ───────────────────────────────────────────────────────────────── */

static int holds(const char *path, const char *text)
{
	char buf[1024] = "";
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	long n = fd < 0 ? 0 : read(fd, buf, sizeof buf - 1);
	close(fd);
	return n > 0 && strstr(buf, text) != NULL;
}

static void check_sys(const char *node)
{
	char path[128], to[256] = "";
	struct stat st;
	printf("# /sys/dev/char/%s\n", node);
	snprintf(path, sizeof path, "/sys/dev/char/%s/device/drm", node);
	check_rc("drm-is-a-directory", stat(path, &st) == 0 ? S_ISDIR(st.st_mode) : -errno, 1);
	snprintf(path, sizeof path, "/sys/dev/char/%s/device/subsystem", node);
	check_that("subsystem-is-platform", readlink(path, to, sizeof to - 1) > 0 && strcmp(strrchr(to, '/'), "/platform") == 0, 0);
	snprintf(path, sizeof path, "/sys/dev/char/%s/device/uevent", node);
	check_that("uevent-names-the-driver", holds(path, "DRIVER=powervr\n"), 0);
	check_that("uevent-has-the-compatibles", holds(path, "OF_COMPATIBLE_0=starfive,jh7110-gpu\n") && holds(path, "OF_COMPATIBLE_N=3\n"), 0);
	check_that("cpu-capacity", holds("/sys/devices/system/cpu/cpu0/cpu_capacity", "1024\n"), 0);
}

/* ── requests every device has ──────────────────────────────────────────── */

struct version {
	int major, minor, patch;
	uint64_t name_len;
	char *name;
	uint64_t date_len;
	char *date;
	uint64_t desc_len;
	char *desc;
};
struct cap {
	uint64_t capability, value;
};
struct pair {
	uint32_t a, b;
};

#define VERSION _IOWR('d', 0x00, struct version)
#define GEM_CLOSE _IOW('d', 0x09, struct pair)
#define GET_CAP _IOWR('d', 0x0c, struct cap)

static long cap(int fd, uint64_t which, uint64_t *value)
{
	struct cap c = {which, 77};
	long rc = result(ioctl(fd, GET_CAP, &c));
	*value = c.value;
	return rc;
}

static void check_requests(int fd, int primary)
{
	char name[16] = "", few[4] = "";
	struct version v = {0};
	struct pair p = {5, 0};
	uint64_t value = 0, mode[8] = {0};
	printf("# requests, %s\n", primary ? "card0" : "renderD128");
	check_rc("version-lengths", result(ioctl(fd, VERSION, &v)), 0);
	check_that("version-is-1.0.0", v.major == 1 && v.minor == 0 && v.patch == 0, v.major);
	check_that("version-tells-the-lengths", v.name_len == 7 && v.date_len == 1 && v.desc_len == 55, (long)v.desc_len);
	v.name = name;
	check_that("version-name", ioctl(fd, VERSION, &v) == 0 && strcmp(name, "powervr") == 0, 0);
	v = (struct version){.name = few, .name_len = 3};
	check_that("version-name-cut", ioctl(fd, VERSION, &v) == 0 && strcmp(few, "pow") == 0 && v.name_len == 7, (long)v.name_len);
	v = (struct version){.name = (char *)8, .name_len = 7};
	check_rc("version-bad-pointer", result(ioctl(fd, VERSION, &v)), -EFAULT);
	check_rc("null-structure", result(ioctl(fd, VERSION, NULL)), -EFAULT);
	check_that("cap-monotonic", cap(fd, 0x6, &value) == 0 && value == 1, (long)value);
	check_that("cap-syncobj", cap(fd, 0x13, &value) == 0 && value == 1, (long)value);
	check_that("cap-timeline", cap(fd, 0x14, &value) == 0 && value == 1, (long)value);
	check_rc("cap-of-a-display", cap(fd, 0x1, &value), -EOPNOTSUPP);
	check_rc("cap-unknown", cap(fd, 0x999, &value), -EOPNOTSUPP);
	check_rc("close-no-buffer", result(ioctl(fd, GEM_CLOSE, &p)), -EINVAL);
	check_rc("display-resources", result(ioctl(fd, _IOWR('d', 0xa0, mode), mode)), primary ? -EOPNOTSUPP : -EACCES);
}

/* ── sync objects ───────────────────────────────────────────────────────── */

struct wait {
	uint64_t handles;
	int64_t timeout;
	uint32_t count, flags, first, pad;
	uint64_t deadline;
};
struct timeline_wait {
	uint64_t handles, points;
	int64_t timeout;
	uint32_t count, flags, first, pad;
	uint64_t deadline;
};
struct array {
	uint64_t handles;
	uint32_t count, pad;
};
struct timeline_array {
	uint64_t handles, points;
	uint32_t count, flags;
};
struct transfer {
	uint32_t from, to;
	uint64_t from_point, to_point;
	uint32_t flags, pad;
};

#define ALL 1u
#define FOR_SUBMIT 2u
#define AVAILABLE 4u

static int gpu; /* the render node */

static uint32_t create(uint32_t flags)
{
	struct pair p = {0, flags};
	return ioctl(gpu, _IOWR('d', 0xbf, struct pair), &p) == 0 ? p.a : 0;
}

static long destroy(uint32_t handle, uint32_t pad)
{
	struct pair p = {handle, pad};
	return result(ioctl(gpu, _IOWR('d', 0xc0, struct pair), &p));
}

static int64_t from_now(long ms)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000000000ll + t.tv_nsec + ms * 1000000ll;
}

/* wait_on returns the result, or 1000 + first_signaled on success. */
static long wait_on(uint32_t *handles, uint32_t count, uint32_t flags, int64_t timeout)
{
	struct wait w = {(uintptr_t)handles, timeout, count, flags, 5, 0, 0};
	long rc = result(ioctl(gpu, _IOWR('d', 0xc3, struct wait), &w));
	return rc != 0 ? rc : 1000 + (long)(int)w.first;
}

static long wait_point(uint32_t handle, uint64_t point, uint32_t flags, int64_t timeout)
{
	struct timeline_wait w = {(uintptr_t)&handle, (uintptr_t)&point, timeout, 1, flags, 0, 0, 0};
	return result(ioctl(gpu, _IOWR('d', 0xca, struct timeline_wait), &w));
}

static long on_array(int nr, uint32_t *handles, uint32_t count, uint32_t pad)
{
	struct array a = {(uintptr_t)handles, count, pad};
	return result(ioctl(gpu, _IOWR('d', nr, struct array), &a));
}

static long signal_point(uint32_t handle, uint64_t point)
{
	struct timeline_array a = {(uintptr_t)&handle, (uintptr_t)&point, 1, 0};
	return result(ioctl(gpu, _IOWR('d', 0xcd, struct timeline_array), &a));
}

static long query(uint32_t handle, uint32_t flags)
{
	uint64_t point = 99;
	struct timeline_array a = {(uintptr_t)&handle, (uintptr_t)&point, 1, flags};
	long rc = result(ioctl(gpu, _IOWR('d', 0xcb, struct timeline_array), &a));
	return rc != 0 ? rc : (long)point;
}

static long move(uint32_t from, uint64_t from_point, uint32_t to, uint64_t to_point, uint32_t flags, uint32_t pad)
{
	struct transfer t = {from, to, from_point, to_point, flags, pad};
	return result(ioctl(gpu, _IOWR('d', 0xcc, struct transfer), &t));
}

static void check_binary(void)
{
	uint32_t h[3] = {create(0), create(1), 0};
	printf("# sync objects\n");
	check_that("create", h[0] != 0 && h[1] != 0 && h[0] != h[1], h[0]);
	check_rc("create-bad-flags", create(2), 0);
	check_rc("wait-for-nothing", wait_on(NULL, 0, 0, 0), 1005);
	check_rc("wait-signalled", wait_on(&h[1], 1, ALL, 0), 1000);
	check_rc("wait-nothing-submitted", wait_on(&h[0], 1, 0, 0), -EINVAL);
	check_rc("wait-for-submit-polls", wait_on(&h[0], 1, FOR_SUBMIT, 0), -ETIME);
	check_rc("wait-any-finds-the-second", wait_on(h, 2, FOR_SUBMIT, 0), 1001);
	check_rc("wait-all-does-not", wait_on(h, 2, FOR_SUBMIT | ALL, 0), -ETIME);
	check_rc("wait-unknown-handle", wait_on(h, 3, FOR_SUBMIT, 0), -ENOENT);
	check_rc("wait-bad-flags", wait_on(h, 1, 64, 0), -EINVAL);
	check_rc("wait-available-is-a-timeline's", wait_on(h, 1, AVAILABLE, 0), -EINVAL);
	check_rc("wait-bad-pointer", wait_on((uint32_t *)8, 1, 0, 0), -EFAULT);
	int64_t began = from_now(0);
	check_rc("wait-times-out", wait_on(&h[0], 1, FOR_SUBMIT, from_now(50)), -ETIME);
	check_that("after-its-time", from_now(0) - began >= 50000000, (long)(from_now(0) - began));
	check_rc("signal", on_array(0xc5, h, 1, 0), 0);
	check_rc("is-signalled", wait_on(&h[0], 1, 0, 0), 1000);
	check_rc("reset", on_array(0xc4, h, 2, 0), 0);
	check_rc("is-empty-again", wait_on(&h[1], 1, 0, 0), -EINVAL);
	check_rc("reset-none", on_array(0xc4, h, 0, 0), -EINVAL);
	check_rc("reset-padding", on_array(0xc4, h, 1, 1), -EINVAL);
	check_rc("destroy", destroy(h[0], 0), 0);
	check_rc("destroy-twice", destroy(h[0], 0), -EINVAL);
	check_rc("destroy-padding", destroy(h[1], 1), -EINVAL);
	check_rc("padding-destroyed-nothing", destroy(h[1], 0), 0);
}

static void check_timeline(void)
{
	uint32_t t = create(0), b = create(0);
	printf("# timelines\n");
	check_rc("query-empty", query(t, 0), 0);
	check_rc("signal-point", signal_point(t, 4), 0);
	check_rc("query", query(t, 0), 4);
	check_rc("query-submitted", query(t, 1), 4);
	check_rc("query-bad-flags", query(t, 2), -EINVAL);
	check_rc("wait-earlier-point", wait_point(t, 2, 0, 0), 0);
	check_rc("wait-later-point", wait_point(t, 5, 0, 0), -EINVAL);
	check_rc("wait-later-point-submit", wait_point(t, 5, FOR_SUBMIT, 0), -ETIME);
	check_rc("wait-available", wait_point(t, 4, AVAILABLE, 0), 0);
	check_rc("signal-point-0-keeps-it", signal_point(t, 0), 0);
	check_rc("and-the-count", query(t, 0), 4);
	check_rc("transfer-to-binary", move(t, 4, b, 0, 0, 0), 0);
	check_rc("binary-has-it", wait_on(&b, 1, 0, 0), 1000);
	check_rc("transfer-to-a-point", move(b, 0, t, 9, 0, 0), 0);
	check_rc("the-point-is-reached", query(t, 0), 9);
	check_rc("transfer-missing-point", move(t, 50, b, 0, 0, 0), -EINVAL);
	check_rc("transfer-no-source", move(12345, 0, b, 0, 0, 0), -ENOENT);
	check_rc("transfer-no-target", move(t, 0, 12345, 0, 0, 0), -ENOENT);
	check_rc("transfer-bad-flags", move(t, 0, b, 0, 1, 0), -EINVAL);
	check_rc("transfer-padding", move(t, 0, b, 0, 0, 1), -EINVAL);
	destroy(t, 0);
	destroy(b, 0);
}

static void *signals_later(void *handle)
{
	usleep(30000);
	on_array(0xc5, handle, 1, 0);
	return NULL;
}

/* A sleeping wait is ended by another thread, and by nothing else; and what
 * it waits for may be destroyed meanwhile. */
static void check_sleeping(void)
{
	uint32_t h = create(0), other;
	pthread_t t;
	printf("# sleeping waits\n");
	pthread_create(&t, NULL, signals_later, &h);
	check_rc("a-signal-ends-a-wait", wait_on(&h, 1, ALL | FOR_SUBMIT, from_now(5000)), 1000 - 1);
	pthread_join(t, NULL);
	destroy(h, 0);
	other = open(RENDER, O_RDWR | O_CLOEXEC);
	struct pair p = {create(1), 0};
	check_rc("another-open-has-none-of-it", result(ioctl(other, _IOWR('d', 0xc0, struct pair), &p)), -EINVAL);
	close(other);
	check_rc("for-ever-is-a-time-too", wait_on(&p.a, 1, 0, INT64_MAX), 1000);
	destroy(p.a, 0);
}

/* ── buffers ────────────────────────────────────────────────────────────── */

struct create_bo {
	uint64_t size;
	uint32_t handle, pad;
	uint64_t flags;
};
struct bo_offset {
	uint32_t handle, pad;
	uint64_t offset;
};

#define PAGE 4096L
#define BYPASS 1
#define PROTECT 2
#define CPU 4

/* make_bo returns the handle, or the error. */
static long make_bo(uint64_t size, uint64_t flags, uint32_t pad)
{
	struct create_bo a = {.size = size, .pad = pad, .flags = flags};
	long rc = result(ioctl(gpu, _IOWR('d', 0x41, struct create_bo), &a));
	return rc == 0 ? (long)a.handle : rc;
}

static long offset_of(int fd, uint32_t handle, uint32_t pad)
{
	struct bo_offset a = {.handle = handle, .pad = pad};
	long rc = result(ioctl(fd, _IOWR('d', 0x42, struct bo_offset), &a));
	return rc == 0 ? (long)a.offset : rc;
}

static long close_bo(uint32_t handle)
{
	struct pair p = {handle, 0};
	return result(ioctl(gpu, GEM_CLOSE, &p));
}

static long map_error(int fd, long bytes, int flags, long offset)
{
	void *p = mmap(NULL, (size_t)bytes, PROT_READ | PROT_WRITE, flags, fd, offset);
	long rc = p == MAP_FAILED ? -errno : 0;
	if (rc == 0) {
		munmap(p, (size_t)bytes);
	}
	return rc;
}

static void check_bo_refusals(void)
{
	printf("# buffers that are refused\n");
	check_rc("no-size", make_bo(0, 0, 0), -EINVAL);
	check_rc("part-of-a-page", make_bo(100, 0, 0), -EINVAL);
	check_rc("a-page-and-a-bit", make_bo(PAGE + 1, CPU, 0), -EINVAL);
	check_rc("padding", make_bo(PAGE, 0, 1), -EINVAL);
	check_rc("flag-3", make_bo(PAGE, 8, 0), -EINVAL);
	check_rc("flag-62-is-the-kernel's", make_bo(PAGE, 1ull << 62, 0), -EINVAL);
	check_rc("flag-63-is-the-kernel's", make_bo(PAGE, 1ull << 63, 0), -EINVAL);
	check_rc("protected-and-mapped", make_bo(PAGE, PROTECT | CPU, 0), -EINVAL);
	check_rc("that-and-bypass", make_bo(PAGE, PROTECT | CPU | BYPASS, 0), -EINVAL);
	check_rc("close-none", close_bo(0), -EINVAL);
	check_rc("close-unknown", close_bo(12345), -EINVAL);
	check_rc("offset-of-none", offset_of(gpu, 0, 0), -ENOENT);
	check_rc("offset-of-unknown", offset_of(gpu, 12345, 0), -ENOENT);
	check_rc("offset-padding-first", offset_of(gpu, 12345, 1), -EINVAL);
	check_rc("map-no-buffer", map_error(gpu, PAGE, MAP_SHARED, 0), -EINVAL);
}

static void check_bo_flags(void)
{
	static const int allowed[] = {0, BYPASS, PROTECT, PROTECT | BYPASS, CPU, CPU | BYPASS};
	printf("# flags\n");
	for (unsigned i = 0; i < sizeof allowed / sizeof allowed[0]; i++) {
		long h = make_bo(2 * PAGE, (uint64_t)allowed[i], 0), at = offset_of(gpu, (uint32_t)h, 0);
		check_that("made", h > 0, h > 0 ? 0 : h);
		check_that("has-an-offset", at > 0 && at % PAGE == 0, at > 0 ? 0 : at);
		check_rc("maps-if-allowed", map_error(gpu, 2 * PAGE, MAP_SHARED, at), allowed[i] & CPU ? 0 : -EINVAL);
		check_rc("closes", close_bo((uint32_t)h), 0);
	}
}

static void check_bo_mapping(void)
{
	long h = make_bo(4 * PAGE, CPU, 0), at = offset_of(gpu, (uint32_t)h, 0);
	int other = open(RENDER, O_RDWR | O_CLOEXEC), zero = 1, status = -1;
	printf("# a buffer's memory\n");
	check_rc("the-offset-stays", offset_of(gpu, (uint32_t)h, 0) == at, 1);
	check_rc("map-too-much", map_error(gpu, 5 * PAGE, MAP_SHARED, at), -EINVAL);
	check_rc("map-from-inside", map_error(gpu, PAGE, MAP_SHARED, at + PAGE), -EINVAL);
	check_rc("map-the-start", map_error(gpu, PAGE, MAP_SHARED, at), 0);
	check_rc("map-private", map_error(gpu, PAGE, MAP_PRIVATE, at), -EINVAL);
	check_that("another-open-may-not", map_error(other, PAGE, MAP_SHARED, at) < 0, 0);
	check_rc("nor-ask-where", offset_of(other, (uint32_t)h, 0), -ENOENT);
	close(other);
	volatile uint64_t *a = mmap(NULL, 4 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, gpu, at);
	volatile uint64_t *b = mmap(NULL, 4 * PAGE, PROT_READ, MAP_SHARED, gpu, at);
	if (a == MAP_FAILED || b == MAP_FAILED) {
		check_rc("maps-twice", -errno, 0);
		return;
	}
	for (long i = 0; i < 4 * PAGE / 8; i++) {
		zero &= a[i] == 0;
		a[i] = (uint64_t)i * 3;
	}
	check_rc("starts-as-zeroes", zero, 1);
	check_rc("the-other-mapping-sees-it", b[4 * PAGE / 8 - 1] == (4 * PAGE / 8 - 1) * 3, 1);
	pid_t child = fork();
	if (child == 0) {
		a[7] = 70;
		_exit(b[8] == 24 ? 0 : 1);
	}
	waitpid(child, &status, 0);
	check_rc("a-child-shares-it", status == 0 && b[7] == 70, 1);
	check_rc("closed-while-mapped", close_bo((uint32_t)h), 0);
	check_rc("closed-once", close_bo((uint32_t)h), -EINVAL);
	check_rc("offset-after-that", offset_of(gpu, (uint32_t)h, 0), -ENOENT);
	check_that("no-new-mapping", map_error(gpu, PAGE, MAP_SHARED, at) < 0, 0);
	a[9] = 90;
	check_rc("the-mappings-stay", b[9] == 90, 1);
	munmap((void *)a, 4 * PAGE);
	munmap((void *)b, 4 * PAGE);
}

/* ── sharing a buffer ───────────────────────────────────────────────────── */

struct prime {
	uint32_t handle, flags;
	int32_t fd;
};
#define HANDLE_TO_FD _IOWR('d', 0x2d, struct prime)
#define FD_TO_HANDLE _IOWR('d', 0x2e, struct prime)
#define SYNC_BUFFER _IOW('b', 0, uint64_t)

static long export_bo(uint32_t handle, uint32_t flags)
{
	struct prime p = {.handle = handle, .flags = flags, .fd = -1};
	return ioctl(gpu, HANDLE_TO_FD, &p) == 0 ? p.fd : -errno;
}

static long import_bo(int device, int fd)
{
	struct prime p = {.fd = fd};
	return ioctl(device, FD_TO_HANDLE, &p) == 0 ? (long)p.handle : -errno;
}

static long sync_bo(int fd, uint64_t flags)
{
	return result(ioctl(fd, SYNC_BUFFER, &flags));
}

static void check_prime_refusals(void)
{
	long h = make_bo(PAGE, CPU, 0), locked = make_bo(PAGE, PROTECT, 0);
	int null = open("/dev/null", O_RDWR | O_CLOEXEC);
	printf("# sharing: what is refused\n");
	check_rc("no-such-buffer", export_bo(12345, 0), -ENOENT);
	check_rc("unknown-flag", export_bo((uint32_t)h, 1), -EINVAL);
	check_rc("a-protected-one", export_bo((uint32_t)locked, O_RDWR), -EPERM);
	check_rc("take-nothing", import_bo(gpu, -1), -EBADF);
	check_rc("take-something-else", import_bo(gpu, null), -EINVAL);
	close(null);
	close_bo((uint32_t)h);
	close_bo((uint32_t)locked);
}

static void check_prime_descriptor(void)
{
	long h = make_bo(3 * PAGE, CPU, 0), no_cpu = make_bo(PAGE, 0, 0);
	int fd = (int)export_bo((uint32_t)h, O_RDWR | O_CLOEXEC), ro = (int)export_bo((uint32_t)h, 0);
	int hidden = (int)export_bo((uint32_t)no_cpu, O_RDWR);
	char byte = 0;
	printf("# a shared buffer's descriptor\n");
	check_that("is-given", fd >= 0, fd);
	check_rc("closes-on-exec", fcntl(fd, F_GETFD), FD_CLOEXEC);
	check_rc("or-not", fcntl(ro, F_GETFD), 0);
	check_rc("its-size", result(lseek(fd, 0, SEEK_END)), 3 * PAGE);
	check_rc("back-to-the-start", result(lseek(fd, 0, SEEK_SET)), 0);
	check_rc("is-not-read", result(read(fd, &byte, 1)), -EINVAL);
	check_rc("maps", map_error(fd, 3 * PAGE, MAP_SHARED, 0), 0);
	check_rc("maps-no-more", map_error(fd, 4 * PAGE, MAP_SHARED, 0), -EINVAL);
	check_rc("one-not-for-writing-maps-for-it", map_error(ro, PAGE, MAP_SHARED, 0), 0);
	check_rc("without-cpu-access", map_error(hidden, PAGE, MAP_SHARED, 0), -EINVAL);
	check_rc("sync-start", sync_bo(fd, 3), 0);
	check_rc("sync-end", sync_bo(fd, 7), 0);
	check_rc("sync-no-direction", sync_bo(fd, 0), -EINVAL);
	check_rc("sync-unknown", sync_bo(fd, 9), -EINVAL);
	check_rc("another-request", result(ioctl(fd, _IO('b', 99), 0)), -ENOTTY);
	close(fd);
	close(ro);
	close(hidden);
	close_bo((uint32_t)h);
	close_bo((uint32_t)no_cpu);
}

/* The memory is one, whoever holds it by what name, until the last lets go. */
static void check_prime_memory(void)
{
	long h = make_bo(2 * PAGE, CPU, 0), taken, again;
	int fd = (int)export_bo((uint32_t)h, O_RDWR | O_CLOEXEC), other = open(RENDER, O_RDWR | O_CLOEXEC);
	volatile uint32_t *mine = mmap(NULL, 2 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, gpu, offset_of(gpu, (uint32_t)h, 0));
	volatile uint32_t *theirs;
	printf("# shared memory\n");
	check_rc("taking-ones-own-gives-its-handle", import_bo(gpu, fd) == h, 1);
	taken = import_bo(other, fd);
	again = import_bo(other, fd);
	check_that("another-open-takes-it", taken > 0, taken);
	check_rc("twice-is-the-same", taken == again, 1);
	mine[5] = 55;
	check_rc("the-first-closes", close_bo((uint32_t)h), 0);
	munmap((void *)mine, 2 * PAGE);
	close(fd);
	theirs = mmap(NULL, 2 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, other, offset_of(other, (uint32_t)taken, 0));
	check_that("still-there", theirs != MAP_FAILED && theirs[5] == 55, theirs == MAP_FAILED ? -errno : (long)theirs[5]);
	munmap((void *)theirs, 2 * PAGE);
	close(other);
}

/* More buffers than minikern once allowed, and a client that leaves them all. */
static void check_many_bos(void)
{
	int keep = gpu, made = 0;
	struct timespec a, b;
	printf("# many buffers\n");
	gpu = open(RENDER, O_RDWR | O_CLOEXEC);
	for (int i = 0; i < 12000; i++) {
		made += make_bo(PAGE, 0, 0) > 0;
	}
	check_rc("twelve-thousand", made, 12000);
	clock_gettime(CLOCK_MONOTONIC, &a);
	close(gpu);
	clock_gettime(CLOCK_MONOTONIC, &b);
	long ms = (b.tv_sec - a.tv_sec) * 1000 + (b.tv_nsec - a.tv_nsec) / 1000000;
	check_that("all-gone-within-a-second", ms < 1000, ms);
	gpu = keep;
}

static long free_kb(void)
{
	char line[128];
	long kb = -1;
	FILE *f = fopen("/proc/meminfo", "r");
	while (f != NULL && fgets(line, sizeof line, f) != NULL && sscanf(line, "MemFree: %ld", &kb) != 1) {
	}
	fclose(f);
	return kb;
}

/* A client that ends without closing its buffers leaves nothing. */
static void check_bo_leaks(void)
{
	int keep = gpu, made = 0, right = 1;
	long before = 0;
	printf("# clients that do not clean up\n");
	for (int round = 0; round < 12; round++) {
		gpu = open(RENDER, O_RDWR | O_CLOEXEC);
		for (int i = 0; i < 100; i++) {
			long h = make_bo(16 * PAGE, CPU, 0);
			volatile uint32_t *p = mmap(NULL, 16 * PAGE, PROT_READ | PROT_WRITE, MAP_SHARED, gpu, offset_of(gpu, (uint32_t)h, 0));
			made += h > 0;
			right &= p != MAP_FAILED;
			if (p != MAP_FAILED) {
				right &= p[16 * PAGE / 4 - 1] == 0;
				p[16 * PAGE / 4 - 1] = 0xdeadbeef;
				munmap((void *)p, 16 * PAGE);
			}
		}
		close(gpu);
		before = round == 1 ? free_kb() : before;
	}
	gpu = keep;
	check_rc("all-made", made, 1200);
	check_rc("all-zero-at-first", right, 1);
	check_that("nothing-left", before - free_kb() < 6400, before - free_kb()); /* a round is 6400 kB */
}

/* With DRITRACE set, minikern's recording of all this, for ioctl_diff.py. */
static void record(const char *command)
{
	int fd = getenv("DRITRACE") == NULL ? -1 : open("/dev/rio-drmtrace", O_RDWR | O_CLOEXEC);
	char buf[4096];
	long n;
	if (fd < 0) {
		return;
	}
	write(fd, command, 1);
	while (*command == '0' && (n = read(fd, buf, sizeof buf)) > 0) {
		write(STDOUT_FILENO, buf, (size_t)n);
	}
	close(fd);
}

int main(void)
{
	check_start();
	if (access(CARD, F_OK) != 0 && errno == ENOENT) {
		printf("there is no %s here\n", CARD);
		return check_result("dri");
	}
	check_listing();
	check_node(CARD, 0);
	check_node(RENDER, 128);
	check_sys("226:0");
	check_sys("226:128");
	record("1");
	int card = open(CARD, O_RDWR | O_CLOEXEC);
	gpu = open(RENDER, O_RDWR | O_CLOEXEC);
	check_requests(card, 1);
	check_requests(gpu, 0);
	check_binary();
	check_timeline();
	check_sleeping();
	check_bo_refusals();
	check_bo_flags();
	check_bo_mapping();
	check_prime_refusals();
	check_prime_descriptor();
	check_prime_memory();
	record("0");
	if (getenv("DRITRACE") == NULL) { // 26400 requests that a comparison does not need
		check_many_bos();
		check_bo_leaks();
	}
	return check_result("dri");
}
