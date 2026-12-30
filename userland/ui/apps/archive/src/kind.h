/* kind: what a file is, told by its first bytes and never by its name
 * alone, and the suffixes archives go by. Pure.
 *
 * A file packed by gzip, bzip2, xz or lzma may hold a tar or one plain
 * file: its first bytes say only how it is packed. Which of the two it is
 * shows when bsdtar lists it. */
#ifndef RIO_ARCHIVE_KIND_H
#define RIO_ARCHIVE_KIND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KIND_HEAD 512u /* the bytes of a file's start that are looked at (a tar's mark is at 257) */

enum archive_kind {
    KIND_UNKNOWN = 0,
    KIND_ZIP,
    KIND_7Z,
    KIND_TAR,
    KIND_GZIP,
    KIND_BZIP2,
    KIND_XZ,
    KIND_LZMA,
    KIND_COUNT,
};

/* The kind the first `n` bytes of a file show. KIND_UNKNOWN for anything
 * else, a file cut short before its mark included. */
enum archive_kind kind_of_bytes(const uint8_t *bytes, size_t n);

/* Whether the kind is a packer, which may hold a tar or a single file. */
bool kind_is_packer(enum archive_kind kind);

/* The kind in words for the foot line: "Zip", "tar.gz". `single`: a packed
 * file with no tar inside ("gzip-packed file"). */
const char *kind_label(enum archive_kind kind, bool single);

/* The suffix an archive made as `word` gets: "zip" gives ".zip", "tar.gz"
 * gives ".tar.gz". NULL for a word that is none of zip, 7z, tar, tar.gz,
 * tar.bz2, tar.xz, tar.lzma. */
const char *kind_suffix_of_word(const char *word);

/* How many bytes at the end of `name` are an archive's suffixes, letters of
 * either case: 7 for "photos.tar.gz", 4 for "a.zip", 0 for "notes.txt". A
 * name that is nothing but a suffix (".zip") has none. */
size_t kind_suffix_length(const char *name);

/* The same for a packer's suffix alone: 3 for "notes.txt.gz", 0 for "a.zip". */
size_t kind_packer_suffix_length(const char *name);

#endif
