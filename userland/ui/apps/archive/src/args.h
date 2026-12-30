/* args: rio-archive's command line, with no screen. Pure.
 *
 *   rio-archive                          the window, empty
 *   rio-archive FILE                     the window, with that archive
 *   rio-archive -extract-here FILE       FILE extracted beside itself
 *   rio-archive -compress KIND PATH...   an archive made beside the first PATH
 *
 * KIND is one of zip, 7z, tar, tar.gz, tar.bz2, tar.xz, tar.lzma. "--" ends
 * the options, for a file whose name begins with "-". */
#ifndef RIO_ARCHIVE_ARGS_H
#define RIO_ARCHIVE_ARGS_H

#include <stdbool.h>

enum args_mode { ARGS_WINDOW = 0, ARGS_OPEN = 1, ARGS_EXTRACT_HERE = 2, ARGS_COMPRESS = 3 };

struct args {
    enum args_mode mode;
    const char *file;    /* the archive, for ARGS_OPEN and ARGS_EXTRACT_HERE */
    const char *suffix;  /* the suffix of the archive to make (".tar.gz"), for ARGS_COMPRESS */
    char *const *path;   /* what to pack */
    int paths;
};

/* The command line read. False for anything that is none of the four
 * forms: an option that is not known, a missing or second file, a kind
 * that is none, -compress with nothing to pack, an empty path. */
bool args_parse(int argc, char *const argv[], struct args *out);

#endif
