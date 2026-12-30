/* fileio — whole files read and written for the image editor (plan E5.3),
 * and the endings of their names. The only part of the program besides the
 * window that touches the disk; what the bytes mean is rimg.h's, pngout.h's
 * and picture.h's. */
#ifndef RIO_IMAGE_FILEIO_H
#define RIO_IMAGE_FILEIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The file's bytes, *n of them, from malloc (the caller frees). NULL with
 * errno: EFBIG for a file longer than `most` (it is not read), EINVAL for an
 * empty one or what is not a plain file, or what opening and reading said. */
uint8_t *fileio_read(const char *path, size_t most, size_t *n);

/* `n` bytes written as the file at `path`: beside it under another name
 * (`<path>.part`) first, then put in its place, so that a write that fails
 * leaves the file that was there whole. 0, or -1 with errno. */
int fileio_write(const char *path, const uint8_t *bytes, size_t n);

/* Whether a file's name ends in `ending` (".rimg"), in either case, with something before it. */
bool fileio_is_named(const char *path, const char *ending);

/* `ending` put after a name that does not end in it. False, with the name left alone, when `room` bytes do not hold it. */
bool fileio_name(char *path, size_t room, const char *ending);

#endif
