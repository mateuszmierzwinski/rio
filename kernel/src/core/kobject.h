/* kobject — every kernel object has a name and an id in one registry (K1).
 *
 * **Why.** When the GPU hangs, the first question is "what is alive and what
 * is it": which threads, which memory areas, which interrupt handlers. A
 * kernel whose objects are anonymous slots answers with numbers; this one
 * answers with names, because each object embeds a `struct kobject` and
 * registers it here (docs/kernel/objects.md). KDL (K3) lists the registry;
 * `/proc` shows the names in Linux's formats.
 *
 * **The header is embedded, never allocated**, so registering cannot fail
 * for want of memory. A full table refuses with id 0 and counts the refusal
 * (`kobject_stats().registry_full`): a name lost is a bug report, never a
 * silent no-op (kernel/CLAUDE.md §5, "a registration whose result is ignored").
 *
 * **Ids never repeat within a boot**: `generation << 16 | slot`, the slot's
 * generation moving on when it is freed, so a stale id finds nothing rather
 * than the slot's next tenant. Id 0 is never issued.
 *
 * **Locking**: callers hold the kernel lock, as for every other change to
 * scheduler and process state; KDL reads with the other harts parked. The
 * module is pure — no `arch/` include — and host-tested (kobject_test).
 */
#ifndef MINIKERN_CORE_KOBJECT_H
#define MINIKERN_CORE_KOBJECT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A name is at most 31 bytes and a NUL (BeOS's B_OS_NAME_LENGTH is 32). */
#define KOBJ_NAME_MAX 32u

/* How many objects can be registered at once: the scheduler's 512 threads
 * and 64 processes, with room for the GPU driver's areas. Every GPU buffer is
 * one: twice what a single program may have (kernel/drmdev.h), so that none
 * can take the registry from the others. 768 KiB. */
#define KOBJ_SLOT_BITS 16u
#define KOBJ_SLOTS (1u << KOBJ_SLOT_BITS)

enum kobject_type {
    KOBJ_NONE = 0, /* "any type" for kobject_each; never registered */
    KOBJ_THREAD,
    KOBJ_PROCESS,
    KOBJ_AREA,
    KOBJ_DEVICE,
    KOBJ_IRQ,
    KOBJ_GPU_CONTEXT, /* reserved for track C */
    KOBJ_GPU_QUEUE,   /* reserved for track C */
    KOBJ_TYPE_COUNT,
};

/* The header an object embeds. Read its fields freely; change them only
 * through the functions below. */
struct kobject {
    uint32_t id;    /* 0 while not registered */
    uint16_t type;  /* enum kobject_type */
    uint16_t flags; /* reserved, 0 */
    uint32_t owner; /* pid of the owning process; 0 = the kernel */
    char name[KOBJ_NAME_MAX];
};

/* What the registry holds, for KDL and /proc/kobjects. */
struct kobject_stats {
    uint32_t live[KOBJ_TYPE_COUNT]; /* registered now, by type */
    uint32_t registered;            /* registrations accepted since boot */
    uint32_t registry_full;         /* registrations refused: table full */
};

/* Empties the registry (boot, and between host tests). */
void kobject_init(void);

/* Registers o as an object of type owned by owner (0 = kernel), named name
 * (truncated and made printable; NULL = ""). Returns the new id, also stored
 * in o->id, or 0 when the table is full, the type is not a real type, or o
 * is already registered. */
uint32_t kobject_register(struct kobject *o, enum kobject_type type, uint32_t owner,
                          const char *name);

/* Removes o from the registry; its id stops finding anything. A no-op for an
 * object that is not registered. */
void kobject_unregister(struct kobject *o);

/* Renames o: truncated to 31 bytes, every byte below 0x20 and 0x7f stored as
 * '?'. Works on an unregistered object too (the name is just stored). */
void kobject_set_name(struct kobject *o, const char *name);

/* The registered object with this id, or NULL (unknown, stale or 0). */
struct kobject *kobject_find(uint32_t id);

/* Calls fn for each registered object of type (KOBJ_NONE = every type), in
 * slot order, until fn returns false. Returns how many objects fn saw. fn
 * must not register or unregister. */
size_t kobject_each(enum kobject_type type, bool (*fn)(const struct kobject *o, void *ctx),
                    void *ctx);

/* The registry's counters. */
struct kobject_stats kobject_stats(void);

/* "thread", "process", ... ; "?" for a value that is not a type. */
const char *kobject_type_name(uint16_t type);

#endif
