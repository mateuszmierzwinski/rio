#include "core/filelock.h"

#include <stdbool.h>
#include <stddef.h>

#include "core/errno.h"

struct held {
    uint64_t key, owner;
    uint32_t type; /* 0: the slot is free */
};

static struct held locks[FILELOCK_MAX];

void filelock_reset(void) {
    for (uint32_t i = 0; i < FILELOCK_MAX; i++) {
        locks[i] = (struct held){0};
    }
}

/* Whether another owner's lock on `key` forbids `type`. */
static bool in_the_way(uint64_t key, uint64_t owner, uint32_t type) {
    for (uint32_t i = 0; i < FILELOCK_MAX; i++) {
        const struct held *h = &locks[i];
        if (h->type != 0u && h->key == key && h->owner != owner &&
            (type == FILELOCK_EXCLUSIVE || h->type == FILELOCK_EXCLUSIVE)) {
            return true;
        }
    }
    return false;
}

/* The owner's own lock on the file, else a free slot, else NULL. */
static struct held *slot_for(uint64_t key, uint64_t owner) {
    struct held *free_one = NULL;
    for (uint32_t i = 0; i < FILELOCK_MAX; i++) {
        if (locks[i].type != 0u && locks[i].key == key && locks[i].owner == owner) {
            return &locks[i];
        }
        free_one = locks[i].type == 0u && free_one == NULL ? &locks[i] : free_one;
    }
    return free_one;
}

int filelock_take(uint64_t key, uint64_t owner, uint32_t type) {
    struct held *slot;
    if (type != FILELOCK_SHARED && type != FILELOCK_EXCLUSIVE) {
        return KERR_INVAL;
    }
    if (in_the_way(key, owner, type)) {
        return KERR_AGAIN;
    }
    slot = slot_for(key, owner);
    if (slot == NULL) {
        return KERR_NOLCK;
    }
    *slot = (struct held){key, owner, type};
    return KERR_OK;
}

void filelock_drop(uint64_t key, uint64_t owner) {
    for (uint32_t i = 0; i < FILELOCK_MAX; i++) {
        if (locks[i].type != 0u && locks[i].key == key && locks[i].owner == owner) {
            locks[i] = (struct held){0};
        }
    }
}

void filelock_drop_owner(uint64_t owner) {
    for (uint32_t i = 0; i < FILELOCK_MAX; i++) {
        if (locks[i].type != 0u && locks[i].owner == owner) {
            locks[i] = (struct held){0};
        }
    }
}

uint32_t filelock_count(void) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < FILELOCK_MAX; i++) {
        n += locks[i].type != 0u ? 1u : 0u;
    }
    return n;
}
