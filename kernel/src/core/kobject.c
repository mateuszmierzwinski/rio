/* kobject — the registry of named kernel objects (kobject.h, K1). */
#include "core/kobject.h"

/* The low bits of an id are its slot; the rest is the slot's generation. */
#define SLOT_MASK (KOBJ_SLOTS - 1u)
#define GENERATION_LIMIT (1u << (32u - KOBJ_SLOT_BITS))

static struct kobject *slots[KOBJ_SLOTS];
static uint32_t generations[KOBJ_SLOTS];
static uint32_t next_free_hint;
static struct kobject_stats stats;

static const char *const type_names[KOBJ_TYPE_COUNT] = {
    [KOBJ_NONE] = "none",           [KOBJ_THREAD] = "thread",       [KOBJ_PROCESS] = "process",
    [KOBJ_AREA] = "area",           [KOBJ_DEVICE] = "device",       [KOBJ_IRQ] = "irq",
    [KOBJ_GPU_CONTEXT] = "gpu_ctx", [KOBJ_GPU_QUEUE] = "gpu_queue",
};

void kobject_init(void) {
    for (uint32_t i = 0; i < KOBJ_SLOTS; i++) {
        slots[i] = 0;
        generations[i] = 1u; /* generation 0 is never used: id 0 stays invalid */
    }
    next_free_hint = 0;
    stats = (struct kobject_stats){0};
}

/* printable_byte keeps a printable ASCII byte and turns anything else into
 * '?': a name reaches a UART and /proc, and a program may choose it. Bytes
 * of 0x80 and above (UTF-8) are kept: they are not control characters. */
static char printable_byte(unsigned char c) {
    return (c < 0x20u || c == 0x7fu) ? '?' : (char)c;
}

void kobject_set_name(struct kobject *o, const char *name) {
    uint32_t i = 0;
    for (; name && name[i] != '\0' && i < KOBJ_NAME_MAX - 1u; i++) {
        o->name[i] = printable_byte((unsigned char)name[i]);
    }
    for (; i < KOBJ_NAME_MAX; i++) {
        o->name[i] = '\0';
    }
}

/* find_free_slot returns a free slot index, searching from the hint, or
 * KOBJ_SLOTS when the table is full. */
static uint32_t find_free_slot(void) {
    for (uint32_t n = 0; n < KOBJ_SLOTS; n++) {
        uint32_t i = (next_free_hint + n) & SLOT_MASK;
        if (slots[i] == 0) {
            next_free_hint = (i + 1u) & SLOT_MASK;
            return i;
        }
    }
    return KOBJ_SLOTS;
}

/* make_id is the id of the object now in slot i. */
static uint32_t make_id(uint32_t i) {
    return (generations[i] << KOBJ_SLOT_BITS) | i;
}

uint32_t kobject_register(struct kobject *o, enum kobject_type type, uint32_t owner,
                          const char *name) {
    if (o == 0 || o->id != 0 || type <= KOBJ_NONE || type >= KOBJ_TYPE_COUNT) {
        return 0;
    }
    uint32_t i = find_free_slot();
    if (i == KOBJ_SLOTS) {
        stats.registry_full++;
        return 0;
    }
    slots[i] = o;
    o->type = (uint16_t)type;
    o->flags = 0;
    o->owner = owner;
    o->id = make_id(i);
    kobject_set_name(o, name);
    stats.live[type]++;
    stats.registered++;
    return o->id;
}

void kobject_unregister(struct kobject *o) {
    if (o == 0 || o->id == 0) {
        return;
    }
    uint32_t i = o->id & SLOT_MASK;
    if (slots[i] != o) {
        return; /* not ours: an id copied into a fresh header, never registered */
    }
    slots[i] = 0;
    generations[i] = (generations[i] + 1u) % GENERATION_LIMIT;
    if (generations[i] == 0) {
        generations[i] = 1u; /* wrap past 0, so no id is ever 0 */
    }
    if (o->type < KOBJ_TYPE_COUNT && stats.live[o->type] > 0) {
        stats.live[o->type]--;
    }
    o->id = 0;
}

struct kobject *kobject_find(uint32_t id) {
    if (id == 0) {
        return 0;
    }
    struct kobject *o = slots[id & SLOT_MASK];
    return (o != 0 && o->id == id) ? o : 0;
}

size_t kobject_each(enum kobject_type type, bool (*fn)(const struct kobject *o, void *ctx),
                    void *ctx) {
    size_t seen = 0;
    for (uint32_t i = 0; i < KOBJ_SLOTS; i++) {
        const struct kobject *o = slots[i];
        if (o == 0 || (type != KOBJ_NONE && o->type != (uint16_t)type)) {
            continue;
        }
        seen++;
        if (!fn(o, ctx)) {
            break;
        }
    }
    return seen;
}

struct kobject_stats kobject_stats(void) {
    return stats;
}

const char *kobject_type_name(uint16_t type) {
    return type < KOBJ_TYPE_COUNT ? type_names[type] : "?";
}
