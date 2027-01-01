#include "pads.h"

#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define READER_TRIES 8u
#define XBOX360_REPORT 20u
#define ANY_PROTOCOL 0x100u
#define ORIGINAL_PRESSED 0x20u /* of 255: a button of the first Xbox pad pressed harder than this is held */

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

/* Whether a USB configuration descriptor has an interface of this class and subclass (and protocol, unless
 * ANY_PROTOCOL is asked). */
static bool has_interface(const uint8_t *config, uint32_t length, uint8_t class, uint8_t subclass, uint32_t protocol) {
    uint32_t end;
    if (config == NULL || length < 9u || config[0] < 9u) {
        return false;
    }
    end = (uint32_t)(config[2] | (config[3] << 8)) < length ? (uint32_t)(config[2] | (config[3] << 8)) : length;
    for (uint32_t at = config[0]; at + 2u <= end && config[at] >= 2u && config[at] <= end - at; at += config[at]) {
        const uint8_t *d = config + at;
        if (d[1] == 4u && d[0] >= 9u && d[5] == class && d[6] == subclass && (protocol == ANY_PROTOCOL || d[7] == protocol)) {
            return true;
        }
    }
    return false;
}

bool pads_is_xbox360(const uint8_t *config, uint32_t length) {
    return has_interface(config, length, 0xffu, 0x5du, 0x01u);
}

bool pads_is_xbox_original(const uint8_t *config, uint32_t length) {
    return has_interface(config, length, 0x58u, 0x42u, ANY_PROTOCOL);
}

/* One of the first Xbox pad's buttons, which say how hard they are pressed: held past a light touch. */
static uint16_t pressed(uint8_t how_hard, uint16_t button) {
    return how_hard > ORIGINAL_PRESSED ? button : 0u;
}

bool pads_xbox_original_report(const uint8_t *report, uint32_t length, struct pad_state *out) {
    uint16_t buttons;
    if (report == NULL || length < XBOX360_REPORT || report[0] != 0x00 || report[1] != XBOX360_REPORT) {
        return false;
    }
    buttons = (uint16_t)(report[2] | pressed(report[4], PAD_A) | pressed(report[5], PAD_B) | pressed(report[6], PAD_X) |
                         pressed(report[7], PAD_Y) | pressed(report[8], PAD_RIGHT_BUMPER) | pressed(report[9], PAD_LEFT_BUMPER));
    *out = (struct pad_state){.buttons = buttons, .left_trigger = report[10], .right_trigger = report[11],
                              .left_x = le16s(report + 12), .left_y = le16s(report + 14),
                              .right_x = le16s(report + 16), .right_y = le16s(report + 18)};
    return true;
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

#define KEYSYM_LEFT 0xff51u
#define KEYSYM_UP 0xff52u
#define KEYSYM_RIGHT 0xff53u
#define KEYSYM_DOWN 0xff54u
#define KEYSYM_RETURN 0xff0du
#define KEYSYM_ESCAPE 0xff1bu

/* Which of the table's keys a pad holds: a bit each, in the order of `keysym_of`. */
static uint32_t keys_held(const struct pad *p) {
    const struct pad_state *s = &p->state;
    const bool held[PADS_KEYS] = {
        (s->buttons & PAD_LEFT) != 0 || s->left_x <= -PADS_STICK_AS_KEY,
        (s->buttons & PAD_RIGHT) != 0 || s->left_x >= PADS_STICK_AS_KEY,
        (s->buttons & PAD_UP) != 0 || s->left_y >= PADS_STICK_AS_KEY,
        (s->buttons & PAD_DOWN) != 0 || s->left_y <= -PADS_STICK_AS_KEY,
        (s->buttons & PAD_A) != 0,
        (s->buttons & PAD_B) != 0,
        (s->buttons & PAD_START) != 0,
        (s->buttons & PAD_BACK) != 0,
        (s->buttons & PAD_X) != 0,
    };
    uint32_t bits = 0;
    for (uint32_t i = 0; p->present && i < PADS_KEYS; i++) {
        bits |= held[i] ? 1u << i : 0u;
    }
    return bits;
}

uint32_t pads_keys_changed(struct pads_keys *k, const struct window_event *e, struct pads_key_change out[PADS_KEYS]) {
    static const uint32_t keysym_of[PADS_KEYS] = {KEYSYM_LEFT, KEYSYM_RIGHT, KEYSYM_UP, KEYSYM_DOWN, ' ',
                                                  KEYSYM_ESCAPE, KEYSYM_RETURN, 'p', 'n'};
    struct pad pad;
    uint32_t now, count = 0;
    (void)pads_event_pad(e, &pad);
    now = keys_held(&pad);
    for (uint32_t i = 0; i < PADS_KEYS; i++) {
        if (((now ^ k->held) >> i & 1u) != 0) {
            out[count++] = (struct pads_key_change){keysym_of[i], (now >> i & 1u) != 0};
        }
    }
    k->held = now;
    return count;
}
