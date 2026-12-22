#include "kernel/membership.h"

#include <stdint.h>

#include "core/errno.h"
#include "kernel/uspace.h"
#include "kernel/xfsmount.h"
#include "lib/ktext.h"

#define GROUP_OTHER_WRITE 0022u
#define MEASURED_MAX 16u

/* A file's hash, kept per inode and size: hashing a program is milliseconds a
 * megabyte, and it is asked at every attach. */
struct measured {
    char path[AREAPOLICY_PATH_MAX + 1u];
    uint64_t ino, size;
    uint8_t sha256[32];
};

static struct measured measured[MEASURED_MAX];
static uint32_t measured_next;

/* The hash of the file at `path` as it is (inode and size), from the cache or
 * taken now. */
static int hash_of(const char *path, uint64_t ino, uint64_t size, uint8_t out[32]) {
    struct measured *m;
    uint64_t hashed_size = 0;
    for (uint32_t i = 0; i < MEASURED_MAX; i++) {
        if (measured[i].ino == ino && measured[i].size == size && ktext_same(measured[i].path, path)) {
            for (uint32_t k = 0; k < 32u; k++) {
                out[k] = measured[i].sha256[k];
            }
            return KERR_OK;
        }
    }
    m = &measured[measured_next++ % MEASURED_MAX];
    int rc = xfsmount_hash_file(path, m->sha256, &hashed_size);
    if (rc != KERR_OK || hashed_size != size) {
        m->path[0] = '\0', m->ino = 0;
        return rc != KERR_OK ? rc : KERR_ACCES;
    }
    ktext_copy(m->path, path, sizeof m->path), m->ino = ino, m->size = size;
    return hash_of(path, ino, size, out);
}

static bool same_hash(const uint8_t a[32], const uint8_t b[32]) {
    uint8_t diff = 0;
    for (uint32_t i = 0; i < 32u; i++) {
        diff |= (uint8_t)(a[i] ^ b[i]);
    }
    return diff == 0;
}

/* Whether the running process is the program member m names: its executable,
 * unchanged since it started, root's and writable by root alone, and, for a
 * measured member, with the hash the policy names. */
bool membership_holds(const struct uproc *p, const struct areapolicy_member *m) {
    uint64_t ino = 0, size = 0;
    uint32_t uid = 1, mode = GROUP_OTHER_WRITE;
    uint8_t hash[32];
    if (!ktext_same(p->exe, m->path) || p->exe_ino == 0 ||
        xfsmount_identity(m->path, &ino, &size, &uid, &mode) != KERR_OK) {
        return false;
    }
    if (ino != p->exe_ino || size != p->exe_size || uid != 0 || (mode & GROUP_OTHER_WRITE) != 0) {
        return false;
    }
    return !m->measured || (hash_of(m->path, ino, size, hash) == KERR_OK && same_hash(hash, m->sha256));
}

/* Every kept measurement forgotten: a policy written is the moment programs
 * were (re)installed, and a file rewritten in place keeps its inode and may
 * keep its size, which is all the cache can tell files apart by (found on the
 * board, 2026-12-21: reinstalled members were refused on their old hashes). */
void membership_forget(void) {
    for (uint32_t i = 0; i < MEASURED_MAX; i++) {
        measured[i].path[0] = '\0', measured[i].ino = 0, measured[i].size = 0;
    }
}
