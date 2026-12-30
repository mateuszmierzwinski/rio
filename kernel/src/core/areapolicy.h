/* areapolicy — the lines that make named shared areas (plan X1.4,
 * docs/kernel/shared-areas.md §4), parsed. Pure, so that it can be attacked on
 * the host (test/cve/areapolicy_cve_test.c): the policy comes from root, but a
 * parser that trusts its input is how a typo becomes a hole.
 *
 *   area core.servers.audio.playback size=1M rw=/usr/sbin/soundd@sha256:<64 hex> ro=/usr/bin/audiotop
 *   port core.servers.display.wayland owner=/sbin/displayd send=/bin/simple-shm
 *   drop core.servers.audio.playback
 *
 * A name is [a-z0-9] words joined by single '.', '-' or '_', at most 63 bytes.
 * The size is decimal bytes, or with K or M, from 1 byte to 64 MiB. A member is
 * rw= or ro= an absolute path (no "..", no "//", printable, at most 255 bytes),
 * with its executable's SHA-256 after "@sha256:" or none (a member by path only,
 * for development). One to 16 members. A port (plan X1.3, docs/kernel/ports.md)
 * has no size, and its members are owner= (may receive) or send=, with at least
 * one owner. `drop` drops the area and the port of that name. Anything else
 * refuses the whole line. */
#ifndef MINIKERN_CORE_AREAPOLICY_H
#define MINIKERN_CORE_AREAPOLICY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AREAPOLICY_NAME_MAX 63u
#define AREAPOLICY_PATH_MAX 255u
/* How many programs one area or port may name. 16 until 2026-12-30, when the
 * desktop's window areas reached it: every program that opens a window is a
 * member of them, and a line with a seventeenth was refused whole, leaving
 * no program able to open a window. A member is 290 bytes in each of the 16
 * areas' and 16 ports' tables: 48 of them make those tables 445 KiB. */
#define AREAPOLICY_MEMBERS_MAX 48u
#define AREAPOLICY_SIZE_MAX (64ull << 20)

enum areapolicy_op { AREAPOLICY_AREA, AREAPOLICY_DROP, AREAPOLICY_PORT };

struct areapolicy_member {
    bool writes;   /* rw (an area) or send (a port); ro or owner otherwise */
    bool owns;     /* owner (a port): the program that receives */
    bool measured; /* sha256 holds the executable's hash */
    uint8_t sha256[32];
    char path[AREAPOLICY_PATH_MAX + 1u];
};

struct areapolicy_line {
    enum areapolicy_op op;
    char name[AREAPOLICY_NAME_MAX + 1u];
    uint64_t size; /* bytes, as written: the caller rounds to pages; 0 for a port */
    uint32_t members;
    struct areapolicy_member member[AREAPOLICY_MEMBERS_MAX];
};

/* Whether name[0..len) is a name by the grammar above. */
bool areapolicy_name_ok(const char *name, size_t len);

/* One line (a trailing new line allowed); 0, or -1 with *out unspecified. */
int areapolicy_parse(const char *text, size_t len, struct areapolicy_line *out);

#endif
