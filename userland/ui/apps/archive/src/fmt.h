/* fmt: sizes, dates and kinds as the words the list shows. Pure but for
 * the time zone, which is the system's. */
#ifndef RIO_ARCHIVE_FMT_H
#define RIO_ARCHIVE_FMT_H

#include <stddef.h>
#include <stdint.h>

#define FMT_SIZE 24u /* room for a size in words */
#define FMT_DATE 24u /* room for a date */

/* "0 B", "999 B", "1.5 KiB", "2.0 GiB", up to EiB: one place after the
 * point from KiB on. `room` of FMT_SIZE holds any size. */
void fmt_size(uint64_t bytes, char *out, size_t room);

/* "2026-12-30 14:05" in local time. "" for a time of 0 (not known), one
 * before 1970 or one past the year 9999. */
void fmt_date(int64_t seconds, char *out, size_t room);

/* An entry's kind (enum entry_type) as a word: "File", "Folder", "Link", "Special". */
const char *fmt_type(uint8_t type);

/* `text` cut to at most `keep` bytes at the edge of a UTF-8 character, with
 * "..." as one character after it when anything was cut. `text` must have
 * room for 3 bytes past `keep`, and one more. */
void fmt_cut(char *text, size_t keep);

#endif
