/* safe: the checks made before anything is extracted, on what the archive
 * says of itself. Pure: no disk, no tool.
 *
 *   - a name that would land outside the folder chosen ("zip slip"): one
 *     from the root, one with a ".." part, a Windows name with a drive or
 *     backslashes doing the same, or no name at all. One such entry refuses
 *     the whole extraction;
 *   - a link that points outside: from the root, or climbing out of the
 *     folder with "..". Such a link is left out of the extraction;
 *   - a bomb: an archive that unpacks to more than there is room for, or to
 *     more than 1000 times its own size and over 1 GiB. The person is asked.
 *
 * bsdtar makes its own checks as well (it is never given -P). */
#ifndef RIO_ARCHIVE_SAFE_H
#define RIO_ARCHIVE_SAFE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SAFE_RATIO 1000u            /* unpacked bytes for one packed byte, past which the person is asked */
#define SAFE_RATIO_FLOOR (1ull << 30) /* and only when more than 1 GiB would be written */

enum safe_name { NAME_FINE = 0, NAME_EMPTY, NAME_ABSOLUTE, NAME_CLIMBS, NAME_WINDOWS, NAME_KINDS };

/* What an entry's name is. A name is read with "/" and "\" both parting it,
 * so "a\..\b" climbs as "a/../b" does. NULL is NAME_EMPTY. */
enum safe_name safe_name(const char *name);

/* Why a name is refused, in words for the person; "" for NAME_FINE. */
const char *safe_name_words(enum safe_name what);

/* Whether a link named `name` in the archive and pointing at `target` stays
 * inside the folder everything is extracted into. False for a target that
 * is empty, from the root, a Windows path from a drive, or one that climbs
 * above the folder, counted from where the link itself stands. */
bool safe_link(const char *name, const char *target);

enum safe_bomb { BOMB_NONE = 0, BOMB_NO_ROOM = 1, BOMB_RATIO = 2 };

/* Whether writing `unpacked` bytes out of an archive of `packed` bytes into
 * a folder with `free_bytes` left is to be asked about first. No room comes
 * before the ratio when both are so. */
enum safe_bomb safe_bomb(uint64_t unpacked, uint64_t packed, uint64_t free_bytes);

#endif
