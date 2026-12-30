#include "input.h"

#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define PAGE 4096u

bool input_attach(struct input *in) {
    void *p;
    memset(in, 0, sizeof *in);
    in->bytes = (sizeof *in->area + PAGE - 1u) / PAGE * PAGE;
    in->fd = open(INPUT_DEVICE, O_RDWR | O_CLOEXEC);
    if (in->fd < 0) {
        return false;
    }
    p = mmap(NULL, in->bytes, PROT_READ | PROT_WRITE, MAP_SHARED, in->fd, 0);
    if (p == MAP_FAILED) {
        input_detach(in);
        return false;
    }
    in->area = p;
    memset(in->area, 0, sizeof *in->area);
    in->area->magic = INPUT_MAGIC, in->area->version = INPUT_VERSION;
    return true;
}

static void deliver(const struct input_event *e, const struct input_handler *h) {
    if (e->kind == INPUT_POINTER) {
        h->pointer(h->ctx, e->x, e->y, e->buttons);
    } else if (e->kind == INPUT_KEY) {
        h->key(h->ctx, e->keysym, e->down != 0);
    } else if (e->kind == INPUT_MOTION && h->motion != NULL) {
        h->motion(h->ctx, e->x, e->y, e->buttons, (int32_t)e->keysym);
    }
}

uint32_t input_drain(struct input *in, const struct input_handler *h) {
    uint32_t written, read, n;
    if (in->area == NULL) {
        return 0;
    }
    written = atomic_load_explicit(&in->area->written, memory_order_acquire);
    read = atomic_load_explicit(&in->area->read, memory_order_relaxed);
    n = written - read;
    if (n > INPUT_EVENTS) {
        read = written - INPUT_EVENTS; /* the oldest are gone */
        n = INPUT_EVENTS;
    }
    for (uint32_t i = 0; i < n; i++) {
        struct input_event e = in->area->event[(read + i) % INPUT_EVENTS]; /* copied once: the writer's memory */
        deliver(&e, h);
    }
    atomic_store_explicit(&in->area->read, written, memory_order_release);
    return n;
}

void input_detach(struct input *in) {
    if (in->area != NULL) {
        munmap(in->area, in->bytes);
    }
    if (in->fd >= 0) {
        close(in->fd);
    }
    in->area = NULL, in->fd = -1;
}
