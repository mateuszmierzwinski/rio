#include "client_areas.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define PAGE 4096u

static void *map(const char *path, size_t bytes) {
    int fd = open(path, O_RDWR | O_CLOEXEC);
    void *p = fd >= 0 ? mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0) : MAP_FAILED;
    if (fd >= 0) {
        close(fd); /* the mapping keeps the area */
    }
    return p == MAP_FAILED ? NULL : p;
}

static size_t control_bytes(void) {
    return WINDOW_CONTROL_BYTES; /* the policy entry's size (window_proto.h) */
}

bool client_areas_map(struct client_areas *a) {
    memset(a, 0, sizeof *a);
    a->control = map(WINDOW_CONTROL_DEVICE, control_bytes());
    if (a->control == NULL) {
        return false;
    }
    memset(a->control, 0, sizeof *a->control);
    a->control->magic = WINDOW_MAGIC, a->control->version = WINDOW_VERSION;
    for (uint32_t i = 0; i < WINDOW_SLOTS; i++) {
        char path[96];
        snprintf(path, sizeof path, "%s%u", WINDOW_SURFACE_PREFIX, i);
        a->surface[i] = map(path, WINDOW_SURFACE_BYTES);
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
        }
    }
    memset(a, 0, sizeof *a);
}
