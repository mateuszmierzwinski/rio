/* areapolicy — the lines that make named shared areas (plan X1.4,
 * docs/kernel/shared-areas.md §4), parsed. Pure, so that it can be attacked on
 * the host (test/cve/areapolicy_cve_test.c): the policy comes from root, but a
 * parser that trusts its input is how a typo becomes a hole.
 *
 *   area core.servers.audio.playback size=1M rw=/usr/sbin/soundd@sha256:<64 hex> ro=/usr/bin/audiotop
 *   drop core.servers.audio.playback
 *
 * A name is [a-z0-9] words joined by single '.', '-' or '_', at most 63 bytes.
 * The size is decimal bytes, or with K or M, from 1 byte to 64 MiB. A member is
 * rw= or ro= an absolute path (no "..", no "//", printable, at most 255 bytes),
 * with its executable's SHA-256 after "@sha256:" or none (a member by path only,
 * for development). One to 16 members. Anything else refuses the whole line. */
#ifndef MINIKERN_CORE_AREAPOLICY_H
#define MINIKERN_CORE_AREAPOLICY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AREAPOLICY_NAME_MAX 63u
#define AREAPOLICY_PATH_MAX 255u
#define AREAPOLICY_MEMBERS_MAX 16u
#define AREAPOLICY_SIZE_MAX (64ull << 20)

enum areapolicy_op { AREAPOLICY_AREA, AREAPOLICY_DROP };

struct areapolicy_member {
    bool writes;   /* rw; ro otherwise */
    bool measured; /* sha256 holds the executable's hash */
    uint8_t sha256[32];
    char path[AREAPOLICY_PATH_MAX + 1u];
};

struct areapolicy_line {
    enum areapolicy_op op;
    char name[AREAPOLICY_NAME_MAX + 1u];
    uint64_t size; /* bytes, as written: the caller rounds to pages */
    uint32_t members;
    struct areapolicy_member member[AREAPOLICY_MEMBERS_MAX];
};

/* Whether name[0..len) is a name by the grammar above. */
bool areapolicy_name_ok(const char *name, size_t len);

/* One line (a trailing new line allowed); 0, or -1 with *out unspecified. */
int areapolicy_parse(const char *text, size_t len, struct areapolicy_line *out);

#endif
