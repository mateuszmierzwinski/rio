#include "pads.h"

#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define READER_TRIES 8u
#define XBOX360_REPORT 20u

struct pads_area *pads_open(bool writer) {
    int fd = open(PADS_DEVICE, (writer ? O_RDWR : O_RDONLY) | O_CLOEXEC);
    void *p = fd >= 0 ? mmap(NULL, PADS_BYTES, writer ? PROT_READ | PROT_WRITE : PROT_READ, MAP_SHARED, fd, 0)
                      : MAP_FAILED;
    struct pads_area *a = p != MAP_FAILED ? p : NULL;
    if (fd >= 0) {
        close(fd);
    }
    if (a != NULL && writer) {
        memset(a, 0, sizeof *a);
        a->magic = PADS_MAGIC;
    }
    return a;
}

/* One slot rewritten by `change`, its count odd for as long as that takes. */
static void rewrite(struct pads_area *a, uint32_t n, void (*change)(struct pad_slot *, const void *), const void *with) {
    struct pad_slot *s;
    if (a == NULL || n >= PADS_MAX) {
        return;
    }
    s = &a->pad[n];
    atomic_fetch_add(&s->changes, 1u);
    change(s, with);
    atomic_fetch_add(&s->changes, 1u);
    atomic_fetch_add(&a->changes, 1u);
}

static void set_identity(struct pad_slot *s, const void *with) {
    const struct pad *p = with;
    s->present = 1;
    s->vendor = p->vendor, s->product = p->product;
    s->state = (struct pad_state){0};
    memcpy(s->name, p->name, sizeof s->name);
}

static void set_state(struct pad_slot *s, const void *with) {
    s->state = *(const struct pad_state *)with;
}

static void set_gone(struct pad_slot *s, const void *with) {
    (void)with;
    s->present = 0;
    s->state = (struct pad_state){0};
}

void pads_put(struct pads_area *a, uint32_t n, uint16_t vendor, uint16_t product, const char *name) {
    struct pad p = {.vendor = vendor, .product = product};
    strncpy(p.name, name, sizeof p.name - 1u);
    rewrite(a, n, set_identity, &p);
}

void pads_move(struct pads_area *a, uint32_t n, const struct pad_state *s) {
    rewrite(a, n, set_state, s);
}

void pads_gone(struct pads_area *a, uint32_t n) {
    rewrite(a, n, set_gone, NULL);
}

bool pads_take(const struct pads_area *a, uint32_t n, struct pad *out) {
    if (a == NULL || n >= PADS_MAX || a->magic != PADS_MAGIC) {
        return false;
    }
    for (uint32_t tries = 0; tries < READER_TRIES; tries++) {
        const struct pad_slot *s = &a->pad[n];
        uint32_t before = atomic_load(&s->changes);
        *out = (struct pad){.present = s->present != 0, .vendor = s->vendor, .product = s->product, .state = s->state};
        memcpy(out->name, s->name, sizeof out->name);
        out->name[sizeof out->name - 1u] = '\0';
        if ((before & 1u) == 0 && atomic_load(&s->changes) == before) {
            return true;
        }
    }
    return false;
}

static int16_t le16s(const uint8_t *p) {
    return (int16_t)(uint16_t)(p[0] | (p[1] << 8));
}

bool pads_xbox360_report(const uint8_t *report, uint32_t length, struct pad_state *out) {
    if (report == NULL || length < XBOX360_REPORT || report[0] != 0x00 || report[1] != XBOX360_REPORT) {
        return false;
    }
    *out = (struct pad_state){.buttons = (uint16_t)((report[2] | (report[3] << 8)) & ~(1u << 11)),
                              .left_trigger = report[4], .right_trigger = report[5],
                              .left_x = le16s(report + 6), .left_y = le16s(report + 8),
                              .right_x = le16s(report + 10), .right_y = le16s(report + 12)};
    return true;
}

bool pads_is_xbox360(const uint8_t *config, uint32_t length) {
    uint32_t end;
    if (config == NULL || length < 9u || config[0] < 9u) {
        return false;
    }
    end = (uint32_t)(config[2] | (config[3] << 8)) < length ? (uint32_t)(config[2] | (config[3] << 8)) : length;
    for (uint32_t at = config[0]; at + 2u <= end && config[at] >= 2u && config[at] <= end - at; at += config[at]) {
        const uint8_t *d = config + at;
        if (d[1] == 4u && d[0] >= 9u && d[5] == 0xffu && d[6] == 0x5du && d[7] == 0x01u) {
            return true;
        }
    }
    return false;
}

static int32_t two(int16_t low, int16_t high) {
    return (int32_t)((uint32_t)(uint16_t)low | ((uint32_t)(uint16_t)high << 16));
}

struct window_event pads_event(uint32_t handle, uint32_t n, const struct pad *p) {
    const struct pad_state *s = &p->state;
    return (struct window_event){
        .kind = EV_PAD, .handle = handle, .keysym = n, .down = p->present ? 1u : 0u,
        .buttons = s->buttons | ((uint32_t)s->left_trigger << 16) | ((uint32_t)s->right_trigger << 24),
        .x = two(s->left_x, s->left_y), .y = two(s->right_x, s->right_y),
        .ok = ((uint32_t)p->vendor << 16) | p->product};
}

uint32_t pads_event_pad(const struct window_event *e, struct pad *out) {
    uint32_t lx = (uint32_t)e->x, rx = (uint32_t)e->y;
    *out = (struct pad){.present = e->down != 0, .vendor = (uint16_t)(e->ok >> 16), .product = (uint16_t)e->ok,
                        .state = {.buttons = (uint16_t)e->buttons, .left_trigger = (uint8_t)(e->buttons >> 16),
                                  .right_trigger = (uint8_t)(e->buttons >> 24),
                                  .left_x = (int16_t)(uint16_t)lx, .left_y = (int16_t)(uint16_t)(lx >> 16),
                                  .right_x = (int16_t)(uint16_t)rx, .right_y = (int16_t)(uint16_t)(rx >> 16)}};
    return e->keysym;
}
