#include "kernel/statcache.h"

#include "kernel/fschange.h"

#define SLOTS 1024u
#define SYS_NEWFSTATAT 79u
#define AT_SYMLINK_NOFOLLOW 0x100u
#define USER_END 0x4000000000ull

struct entry {
    uint32_t seq; /* odd while it is being written */
    uint32_t len;
    uint64_t as_of;
    uint32_t flags, uid, gid, pad;
    char path[STATCACHE_PATH];
    uint64_t stat[STATCACHE_STAT / 8u];
};

static struct entry table[SLOTS];
static uint64_t answered, kept;
static bool off;

void statcache_enable(bool on) {
    off = !on;
}

void statcache_counts(uint64_t *a, uint64_t *k) {
    *a = __atomic_load_n(&answered, __ATOMIC_RELAXED);
    *k = kept;
}

static uint32_t slot_of(const char *path, uint32_t len, uint32_t flags) {
    uint64_t h = 0xcbf29ce484222325ull ^ flags;
    for (uint32_t i = 0; i < len; i++) {
        h = (h ^ (uint8_t)path[i]) * 0x100000001b3ull;
    }
    return (uint32_t)((h ^ (h >> 31)) % SLOTS);
}

void statcache_keep(uint64_t as_of, const char *path, uint32_t flags, struct statcache_asker who,
                    const uint8_t stat[STATCACHE_STAT]) {
    uint32_t len = 0;
    struct entry *e;
    while (len < STATCACHE_PATH && path[len] != '\0') {
        len++;
    }
    if (off || len == 0 || len >= STATCACHE_PATH || path[0] != '/') {
        return;
    }
    e = &table[slot_of(path, len, flags)];
    __atomic_store_n(&e->seq, e->seq + 1u, __ATOMIC_RELEASE); /* written under the kernel lock: one writer */
    e->len = len, e->as_of = as_of, e->flags = flags, e->uid = who.uid, e->gid = who.gid;
    __builtin_memcpy(e->path, path, len);
    __builtin_memcpy(e->stat, stat, STATCACHE_STAT);
    __atomic_store_n(&e->seq, e->seq + 1u, __ATOMIC_RELEASE);
    kept++;
}

/* The program's path at `at` into `out`: its length, or 0 when it is not one this keeps (not absolute, too
 * long, or memory that did not hold still). Read a word at a time under the trap's guard. */
static uint32_t path_of_the_program(uint64_t at, char *out) {
    uint64_t word_at = at & ~3ull;
    uint32_t skip = (uint32_t)(at & 3u), len = 0;
    for (;;) {
        uint32_t word = 0;
        if (word_at >= USER_END || trap_load_user_word(word_at, &word) != 0) {
            return 0;
        }
        for (uint32_t b = skip; b < 4u; b++) {
            char c = (char)(word >> (8u * b));
            if (c == '\0') {
                return len != 0 && out[0] == '/' ? len : 0u;
            }
            if (len + 1u >= STATCACHE_PATH) {
                return 0;
            }
            out[len++] = c;
        }
        skip = 0;
        word_at += 4u;
    }
}

/* The entry's answer into `stat`, if it is of this path and asker and nothing has changed since. */
static bool entry_answers(const struct entry *e, const char *path, uint32_t len, uint32_t flags,
                          struct statcache_asker who, uint64_t *stat) {
    uint32_t before = __atomic_load_n(&e->seq, __ATOMIC_ACQUIRE);
    if ((before & 1u) != 0 || e->len != len || e->flags != flags || e->uid != who.uid || e->gid != who.gid ||
        e->as_of != fschange_now() || __builtin_memcmp(e->path, path, len) != 0) {
        return false;
    }
    __builtin_memcpy(stat, e->stat, STATCACHE_STAT);
    return __atomic_load_n(&e->seq, __ATOMIC_ACQUIRE) == before && e->as_of == fschange_now();
}

bool statcache_answer(struct trapframe *tf, struct statcache_asker who) {
    char path[STATCACHE_PATH];
    uint64_t stat[STATCACHE_STAT / 8u], to = tf->x[12];
    uint32_t flags = (uint32_t)tf->x[13], len;
    if (off || tf->x[17] != SYS_NEWFSTATAT || (flags & ~AT_SYMLINK_NOFOLLOW) != 0 || (to & 7u) != 0 ||
        to >= USER_END - STATCACHE_STAT) {
        return false;
    }
    len = path_of_the_program(tf->x[11], path);
    if (len == 0 || !entry_answers(&table[slot_of(path, len, flags)], path, len, flags, who, stat)) {
        return false;
    }
    for (uint32_t i = 0; i < STATCACHE_STAT / 8u; i += 2u) {
        if (trap_store_user_pair(to + i * 8u, stat[i], stat[i + 1u]) != 0) {
            return false; /* the usual way stores it, or reports the fault */
        }
    }
    tf->x[10] = 0;
    __atomic_add_fetch(&answered, 1u, __ATOMIC_RELAXED);
    return true;
}
