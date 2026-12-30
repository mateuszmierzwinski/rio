/* file — a text file read whole and written whole (the editor's only way to
 * the disk).
 *
 * Read: a regular file of at most FILE_BYTES_MAX bytes that is UTF-8 and has
 * no NUL byte; anything else is refused with a reason, never mended. Its
 * line ends are found and the text handed over with LF alone.
 *
 * Written: to a new file beside the one named, made sure of on the disk,
 * then renamed over it, so a failure at any point leaves the file as it
 * was. The line ends are written as they were found. */
#ifndef RIO_EDIT_FILE_H
#define RIO_EDIT_FILE_H

#include <stdint.h>

#include "buffer.h"
#include "endings.h"

#define FILE_BYTES_MAX BUFFER_BYTES_MAX /* 16 MiB */

enum file_result {
    FILE_OK,
    FILE_MISSING,   /* there is no such file */
    FILE_FAILED,    /* the system refused: errno says why */
    FILE_NOT_PLAIN, /* a folder, a device */
    FILE_TOO_LARGE,
    FILE_BINARY,    /* a NUL byte in it */
    FILE_NOT_UTF8,
    FILE_NO_MEMORY,
    FILE_RESULTS,
};

struct file_text {
    char *text; /* the caller's to free; LF line ends */
    uint32_t n;
    enum endings endings; /* as they were in the file */
};

/* The file's text into `*out`; on anything but FILE_OK nothing is handed over. */
enum file_result file_read(const char *path, struct file_text *out);

/* `n` bytes of text (LF line ends) written as the file `path`, with the
 * line ends asked for. */
enum file_result file_write(const char *path, const char *text, uint32_t n, enum endings endings);

/* Why, for the person: the end of a sentence that begins "Not opened: " or "Not saved: ". */
const char *file_said(enum file_result r);

#endif
