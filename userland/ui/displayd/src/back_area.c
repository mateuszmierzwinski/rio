#include "back_area.h"

#include <fcntl.h>
#include <stddef.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

/* The kernel's requests on a named area (kernel/src/kernel/namedarea.h). */
struct area_range {
    uint64_t offset, bytes;
};
#define AREA_GPU_PART 0x40104101u
#define AREA_FRESH 0x40104102u
#define PAGE 4096u

bool back_area_open(struct back_area *b, int32_t width, int32_t height) {
    uint64_t bytes = ((uint64_t)width * (uint64_t)height * 4u + PAGE - 1u) & ~(uint64_t)(PAGE - 1u);
    void *map;
    *b = (struct back_area){.fd = open("/dev/area/" BACK_AREA_NAME, O_RDWR | O_CLOEXEC)};
    if (b->fd < 0) {
        return false;
    }
    map = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, b->fd, 0);
    if (map == MAP_FAILED) {
        close(b->fd);
        b->fd = -1;
        return false;
    }
    b->px = map, b->bytes = bytes;
    return true;
}

int back_area_for_gpu(const struct back_area *b) {
    struct area_range all = {0, b->bytes};
    return b->fd >= 0 ? ioctl(b->fd, AREA_GPU_PART, &all) : -1;
}

void back_area_fresh(const struct back_area *b, uint64_t offset, uint64_t bytes) {
    struct area_range r = {offset & ~(uint64_t)(PAGE - 1u), 0};
    r.bytes = ((offset + bytes + PAGE - 1u) & ~(uint64_t)(PAGE - 1u)) - r.offset;
    if (b->fd >= 0 && r.offset < b->bytes) {
        r.bytes = r.bytes > b->bytes - r.offset ? b->bytes - r.offset : r.bytes;
        (void)ioctl(b->fd, AREA_FRESH, &r);
    }
}
