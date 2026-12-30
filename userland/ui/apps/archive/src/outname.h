/* outname: what the things rio-archive makes are called, with no disk:
 * the folder an archive is extracted into ("photos.tar.gz" gives "photos"),
 * the file a single packed file becomes ("notes.txt.gz" gives "notes.txt"),
 * the archive made of some files, and the numbered names tried when one is
 * taken ("photos (2)", "notes (2).txt"). Pure. */
#ifndef RIO_ARCHIVE_OUTNAME_H
#define RIO_ARCHIVE_OUTNAME_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define OUT_PATH_MAX 2048u
#define OUT_NAME_MAX 256u
#define OUT_NUMBER_MAX 999u /* the last " (n)" tried */
#define OUT_SEVERAL "Archive" /* what an archive of several things is called */

/* `path` made a path from the root: itself when it is one, else `cwd`, a
 * slash and the path. False for an empty path, a `cwd` that is not from the
 * root, or too little room. */
bool out_absolute(const char *cwd, const char *path, char *out, size_t room);

/* A path from the root parted into its folder and its last name, slashes at
 * its end dropped: "/a/b/c.zip" gives "/a/b" and "c.zip", "/c" gives "/"
 * and "c". False for "/" itself, a path not from the root, a last name of
 * "." or "..", or too little room. */
bool out_split(const char *path, char *folder, size_t folder_room, char *name, size_t name_room);

/* An archive's name without its suffixes: "photos.tar.gz" gives "photos". A
 * name with no suffix known stays whole. False for too little room. */
bool out_stem(const char *name, char *out, size_t room);

/* What a single packed file unpacks to: "notes.txt.gz" gives "notes.txt";
 * a name without a packer's suffix gets ".out" added, so the new file is
 * never the packed one. False for too little room. */
bool out_unpacked(const char *name, char *out, size_t room);

/* A name parted where its number goes: "notes.txt" into "notes" and ".txt",
 * "photos" into "photos" and "", ".profile" into ".profile" and "". */
bool out_part(const char *name, char *stem, size_t stem_room, char *suffix, size_t suffix_room);

/* `folder`/`stem``suffix` for number 1, `folder`/`stem` (n)`suffix` from 2
 * on. False for a number of 0 or past OUT_NUMBER_MAX, or too little room. */
bool out_numbered(const char *folder, const char *stem, const char *suffix, uint32_t number, char *out, size_t room);

/* The folder all the paths (each from the root) stand in, when it is one
 * folder for them all. False when they differ, when any cannot be parted,
 * or for no paths. */
bool out_same_folder(const char *const *paths, size_t count, char *folder, size_t room);

#endif
