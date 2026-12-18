/* ptyname — the number in a pseudo-terminal slave's path, `/dev/pts/<n>`.
 *
 * A path from `open` is untrusted: this is total over any NUL-terminated
 * string, and accepts only the canonical decimal spelling below a bound, so
 * that one slave has one name (no `/dev/pts/007`, no sign, no overflow).
 */
#ifndef MINIKERN_CORE_PTYNAME_H
#define MINIKERN_CORE_PTYNAME_H

#include <stdint.h>

/* The slave number `path` names when it is below `limit`, else `limit`. */
uint32_t ptyname_number(const char *path, uint32_t limit);

#endif
