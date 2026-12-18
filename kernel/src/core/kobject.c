/* kobject — the registry of named kernel objects (kobject.h, K1), built on
 * the generation-checked handle table of core/handles.h (C0.5). */
#include "core/kobject.h"

#include "core/handles.h"

static void *objs[KOBJ_SLOTS];
static uint32_t gens[KOBJ_SLOTS];
static struct handles table;
static struct kobject_stats stats;

static const char *const type_names[KOBJ_TYPE_COUNT] = {
    [KOBJ_NONE] = "none",           [KOBJ_THREAD] = "thread",       [KOBJ_PROCESS] = "process",
    [KOBJ_AREA] = "area",           [KOBJ_DEVICE] = "device",       [KOBJ_IRQ] = "irq",
    [KOBJ_GPU_CONTEXT] = "gpu_ctx", [KOBJ_GPU_QUEUE] = "gpu_queue",
};

void kobject_init(void) {
    (void)handles_init(&table, objs, gens, KOBJ_SLOT_BITS);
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

uint32_t kobject_register(struct kobject *o, enum kobject_type type, uint32_t owner,
                          const char *name) {
    if (o == 0 || o->id != 0 || type <= KOBJ_NONE || type >= KOBJ_TYPE_COUNT) {
        return 0;
    }
    uint32_t id = handles_add(&table, o);
    if (id == 0) {
        return 0; /* full: counted by the table (kobject_stats().registry_full) */
    }
    o->type = (uint16_t)type;
    o->flags = 0;
    o->owner = owner;
    o->id = id;
    kobject_set_name(o, name);
    stats.live[type]++;
    stats.registered++;
    return o->id;
}

void kobject_unregister(struct kobject *o) {
    if (o == 0 || o->id == 0 || handles_find(&table, o->id) != o) {
        return; /* not ours: an id copied into a fresh header, never registered */
    }
    (void)handles_remove(&table, o->id);
    if (o->type < KOBJ_TYPE_COUNT && stats.live[o->type] > 0) {
        stats.live[o->type]--;
    }
    o->id = 0;
}

struct kobject *kobject_find(uint32_t id) {
    return handles_find(&table, id);
}

/* each_filter is kobject_each's walk state: the type asked for and the
 * caller's callback, for the handle table's iteration. */
struct each_filter {
    enum kobject_type type;
    bool (*fn)(const struct kobject *o, void *ctx);
    void *ctx;
    size_t seen;
};

/* each_visit applies the type filter, counts, and passes the stop on. */
static bool each_visit(uint32_t handle, void *obj, void *ctx) {
    struct each_filter *f = ctx;
    const struct kobject *o = obj;
    (void)handle;
    if (f->type != KOBJ_NONE && o->type != (uint16_t)f->type) {
        return true;
    }
    f->seen++;
    return f->fn(o, f->ctx);
}

size_t kobject_each(enum kobject_type type, bool (*fn)(const struct kobject *o, void *ctx),
                    void *ctx) {
    struct each_filter f = {type, fn, ctx, 0};
    (void)handles_each(&table, each_visit, &f);
    return f.seen;
}

struct kobject_stats kobject_stats(void) {
    struct kobject_stats s = stats;
    s.registry_full = (uint32_t)table.refused;
    return s;
}

const char *kobject_type_name(uint16_t type) {
    return type < KOBJ_TYPE_COUNT ? type_names[type] : "?";
}
