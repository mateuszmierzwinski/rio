#include "client_areas.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define PAGE 4096u

/* The area mapped; its descriptor is kept in `*keep` when one is asked for
 * (the mapping alone keeps the area). */
static void *map(const char *path, size_t bytes, int *keep) {
    int fd = open(path, O_RDWR | O_CLOEXEC);
    void *p = fd >= 0 ? mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    if (keep != NULL && p != MAP_FAILED) {
        *keep = fd;
    } else if (fd >= 0) {
        close(fd);
    }
    return p == MAP_FAILED ? NULL : p;
}

struct area_range { /* the kernel's struct namedarea_range */
    uint64_t offset, bytes;
};
#define AREA_FRESH 0x40104102u /* NAMEDAREA_IOC_FRESH */

void client_areas_fresh(const struct client_areas *a, uint32_t slot, uint32_t offset, uint32_t bytes) {
    struct area_range r = {offset, bytes};
    if (slot < WINDOW_SLOTS && a->surface[slot] != NULL && a->surface_fd[slot] >= 0) {
        (void)ioctl(a->surface_fd[slot], AREA_FRESH, &r);
    }
}

static size_t control_bytes(void) {
    return WINDOW_CONTROL_BYTES; /* the policy entry's size (window_proto.h) */
}

bool client_areas_map(struct client_areas *a) {
    memset(a, 0, sizeof *a);
    a->control = map(WINDOW_CONTROL_DEVICE, control_bytes(), NULL);
    if (a->control == NULL) {
        return false;
    }
    memset(a->control, 0, sizeof *a->control);
    a->control->magic = WINDOW_MAGIC, a->control->version = WINDOW_VERSION;
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        char path[96];
        snprintf(path, sizeof path, "%s%u", WINDOW_SURFACE_PREFIX, i);
        a->surface_fd[i] = -1;
        a->surface[i] = map(path, WINDOW_SURFACE_BYTES, &a->surface_fd[i]);
    }
    atomic_store(&a->control->server, (uint32_t)getpid());
    return true;
}

void client_areas_unmap(struct client_areas *a) {
    if (a->control != NULL) {
        atomic_store(&a->control->server, 0u);
        munmap(a->control, control_bytes());
    }
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        if (a->surface[i] != NULL) {
            munmap(a->surface[i], WINDOW_SURFACE_BYTES);
            close(a->surface_fd[i]);
        }
    }
    memset(a, 0, sizeof *a);
}
