/* files_io — a folder read from the disk into a files_list (see files.h). */
#ifndef RIO_FILES_IO_H
#define RIO_FILES_IO_H

#include "filekind.h"
#include "files.h"

/* The folder's entries, unsorted, without "." and "..": 0, or -1 with errno
 * (not a folder, not allowed, gone). A name too long for its room is counted
 * in `more`, not shown cut: a cut name would open something else. */
int files_read(const char *path, struct files_list *out);

/* A new empty folder or file `name` in `dir`: 0, or -1 with errno (EEXIST
 * when something of that name is there). */
int files_make_folder(const char *dir, const char *name);
int files_make_file(const char *dir, const char *name);

/* A copy of the file or folder at `from` put into folder `dir` under its own
 * name, or the first free "name 2", "name 3": a folder with all that is in
 * it. The name it got into `made` (FILES_NAME). 0, or -1 with errno; what
 * was copied before a failure stays. A folder is not copied into itself. */
int files_copy_into(const char *from, const char *dir, char *made);

/* What Details shows of a file or folder, and of the disk it is on. */
struct files_details {
    bool dir;
    uint64_t bytes;      /* a file's size */
    uint64_t on_disk;    /* the bytes its blocks take on the disk */
    long long modified;  /* seconds since 1970 */
    uint32_t mode;       /* its permission bits */
    char filesystem[16]; /* "xfs", "vfat", ...; "" when not known */
    char mounted_at[64]; /* where that filesystem is mounted */
    uint64_t disk_bytes, disk_free;
};

/* 0, or -1 with errno. */
/* What the file at `path` holds, by its first FILEKIND_PEEK bytes;
 * FILEKIND_UNKNOWN when it cannot be opened or read. */
enum filekind files_io_kind(const char *path);

int files_details_of(const char *path, struct files_details *out);

#endif
