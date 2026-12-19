// SPDX-License-Identifier: MIT
//
// C2.2 and C6.4: what the GPU's driver says of the device. Asks
// DRM_IOCTL_PVR_DEV_QUERY for everything, rightly and wrongly, and prints each
// answer as raw bytes: one line a question. It judges nothing. The output
// under the Linux oracle (refs/linux-oracle/dev-query.txt) is what minikern's
// must be, byte for byte. Pointers are printed as P.
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>

enum { GPU_INFO, RUNTIME_INFO, QUIRKS, ENHANCEMENTS, HEAPS, STATIC_AREAS, NO_SUCH };
static const char *const names[] = {"gpu-info", "runtime-info", "quirks", "enhancements", "heaps", "static-areas", "no-such"};

struct args {
	uint32_t type, size;
	uint64_t pointer;
};
/* The four queries that lead to a list: a count and a pointer, in two orders. */
struct numbers {
	uint64_t list;
	uint16_t count, b;
	uint32_t c;
};
struct objects {
	uint32_t stride, count;
	uint64_t list;
};

#define ROOM 512
static int fd;
static _Alignas(8) unsigned char answer[ROOM], list[ROOM];

static void bytes(const char *what, const unsigned char *p, size_t n)
{
	uint64_t at = (uint64_t)(uintptr_t)list;
	printf(" %s=", what);
	for (size_t i = 0; i < n; i++) {
		if (i % 8 == 0 && i + 8 <= n && memcmp(p + i, &at, 8) == 0) {
			printf("PPPPPPPPPPPPPPPP");
			i += 7;
			continue;
		}
		printf("%02x", p[i]);
	}
}

/* ask sends what is in `answer`, saying it has `size` bytes, and prints 16
 * bytes more than that, which must still be as they were. */
static void ask(int type, const char *how, uint32_t size, uint64_t pointer, size_t listed)
{
	struct args a = {(uint32_t)type, size, pointer};
	int rc = ioctl(fd, _IOWR('d', 0x40, struct args), &a);
	printf("%s %s size=%u: rc=%d size=%u", names[type], how, size, rc == 0 ? 0 : -errno, a.size);
	if (pointer == (uint64_t)(uintptr_t)answer) {
		bytes("answer", answer, size + 16);
	}
	if (listed != 0) {
		bytes("list", list, listed);
	}
	printf("\n");
}

static void fresh(const void *head, size_t n)
{
	memset(answer, 0xaa, sizeof answer);
	memset(list, 0xbb, sizeof list);
	if (head != NULL) {
		memset(answer, 0, 64);
		memcpy(answer, head, n);
	}
}

#define HERE ((uint64_t)(uintptr_t)answer)
#define LIST ((uint64_t)(uintptr_t)list)

/* Every size from nothing to more than it is. */
static void plain(int type)
{
	ask(type, "how-big", 0, 0, 0);
	ask(type, "how-big-with-a-size", 77, 0, 0);
	for (uint32_t size = 0; size <= 48; size += 4) {
		fresh(NULL, 0);
		ask(type, "plain", size, HERE, 0);
	}
	ask(type, "bad-pointer", 32, 8, 0);
}

static void numbers(int type)
{
	const struct {
		const char *how;
		struct numbers n;
	} cases[] = {
		{"how-many", {0, 0, 0, 0}},
		{"how-many-with-a-count", {0, 9, 0, 0}},
		{"room-for-16", {LIST, 16, 0, 0}},
		{"room-for-none", {LIST, 0, 0, 0}},
		{"second-count", {LIST, 16, 5, 0}},
		{"padding", {LIST, 16, 0, 1}},
		{"bad-list", {8, 16, 0, 0}},
	};
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		for (uint32_t size = 12; size <= 24; size += 4) {
			fresh(&cases[i].n, sizeof cases[i].n);
			ask(type, cases[i].how, size, HERE, 72);
		}
	}
}

static void objects(int type, uint32_t stride)
{
	const struct {
		const char *how;
		struct objects o;
	} cases[] = {
		{"how-many", {0, 0, 0}},
		{"how-many-with-a-count", {7, 9, 0}},
		{"all", {stride, 6, LIST}},
		{"two", {stride, 2, LIST}},
		{"none", {stride, 0, LIST}},
		{"more-than-there-are", {stride, 12, LIST}},
		{"longer-ones", {stride + 8, 6, LIST}},
		{"shorter-ones", {stride - 8, 6, LIST}},
		{"no-stride", {0, 6, LIST}},
		{"bad-list", {stride, 6, 8}},
	};
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		for (uint32_t size = 12; size <= 24; size += 4) {
			fresh(&cases[i].o, sizeof cases[i].o);
			ask(type, cases[i].how, size, HERE, 6 * (stride + 8));
		}
	}
}

int main(void)
{
	fd = open("/dev/dri/renderD128", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		printf("there is no /dev/dri/renderD128 here: %s\n", strerror(errno));
		return 1;
	}
	for (int type = GPU_INFO; type <= NO_SUCH; type++) {
		plain(type);
	}
	numbers(QUIRKS);
	numbers(ENHANCEMENTS);
	objects(HEAPS, 24);
	objects(STATIC_AREAS, 16);
	return 0;
}
