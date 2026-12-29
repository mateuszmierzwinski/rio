/* `/proc`: files the kernel makes up when they are read.
 *
 * **A table of paths and generators, not a special case per file.** The
 * kernel log already had a synthesised path — `/dev/virtual/kernel_logger` —
 * wired as a branch in the open path, and the roadmap wants several more
 * (`/proc/ps/by-pid/...` and the rest). A second branch would have been
 * tolerable and a fifth would not, so this is the mechanism those go in.
 *
 * Each file is generated **whole, at open**, into a snapshot the descriptor
 * then reads. That is deliberate: a `/proc` file read in two `read` calls
 * must not change between them, or a program parsing it sees a line from
 * before and a line from after. It is the same reasoning the kernel log's
 * snapshot already used, generalised.
 *
 * The cost is that a file has to fit in the snapshot, which bounds what
 * belongs here: counters and a few lines of state, not a data stream.
 */
#ifndef KERNEL_PROCFS_H
#define KERNEL_PROCFS_H

#include <stdbool.h>

#include "core/taskpath.h"
#include "core/types.h"

/* How much one `/proc` file may produce. Four kilobytes is a page and far
 * more than any of these need; a generator that would exceed it is
 * truncated and says so, rather than silently losing its tail. */
#define PROCFS_MAX_BYTES 4096u

/* A generator writes text and returns how many bytes it wrote. It is given
 * the room it has and must not exceed it. */
typedef uint32_t (*procfs_fn)(char *out, uint32_t room);

/* Registers a path. Called from the composition root, before anything can
 * open one — a port installed late is a port that was not installed, which
 * this tree has paid for twice. */
int procfs_add(const char *path, procfs_fn fn);

/* Registers a **link**: fn writes its target (no newline). readlink and
 * the path walk follow it; a stat that does not follow sees a link. An
 * empty target means the caller may not see it (another user's process):
 * readlink answers KERR_ACCES, as Linux does. */
int procfs_add_link(const char *path, procfs_fn fn);

/* **A file programs may write**, as sysfs's `/sys/power/state`: `fn` is given
 * what was written (copied in, at most PROCFS_WRITE_MAX bytes, a trailing
 * newline kept) and answers how many bytes it took, or an error; it says who
 * may (`uspace_euid`). The path must already be registered for reading.
 * KERR_NOENT when it is not. */
#define PROCFS_WRITE_MAX 192u
typedef int32_t (*procfs_write_fn)(const char *text, uint32_t n);
int procfs_add_writer(const char *path, procfs_write_fn fn);

/* The writer of `path`, NULL for a read-only file. */
procfs_write_fn procfs_writer(const char *path);

/* Whether path is /proc/self/fd/<n> or /proc/<pid>/fd/<n>, with the pid (0
 * for self) and the number. The number is canonical: no sign, no leading
 * zero. */
bool procfs_fd_number(const char *path, uint32_t *pid, uint32_t *n);

/* The writer of `path` for the process `caller`: the path itself, or
 * /proc/<pid>/X when pid is the caller's own and /proc/self/X has one.
 * Nobody writes another process's file. */
procfs_write_fn procfs_writer_for(const char *path, uint32_t caller);

/* For writers: whether `text` (n bytes, a trailing newline or spaces
 * allowed) is `word`. */
bool procfs_written_word(const char *text, uint32_t n, const char *word);

/* `/proc/<pid>/fd/<n>`: the links whose names are numbers. fn writes what
 * descriptor n of process pid (0: the caller) is and returns its length, 0
 * when there is no such descriptor or the caller may not see it. */
#define PROCFS_DESCRIPTORS 1024u /* how many a directory asks about: FD_MAX (procfiles.c checks) */
typedef uint32_t (*procfs_descriptor_fn)(uint32_t pid, uint32_t n, char *out, uint32_t room);
void procfs_set_descriptors(procfs_descriptor_fn fn);

/* Whether path is such a directory, and whose. */
bool procfs_fd_dir(const char *path, uint32_t *pid);

/* Descriptor n of pid as a link's target, through fn; 0 for none. */
uint32_t procfs_descriptor(uint32_t pid, uint32_t n, char *out, uint32_t room);

/* A process's threads, for /proc/<pid>/task and the names in it
 * (core/taskpath.h). `name` writes a thread's and returns its length, 0 when
 * the process (0: the caller's) has no such thread; tid 0 is its first.
 * `at` gives its `index`th thread's id, 0 past the last. */
struct procfs_threads {
    uint32_t (*name)(uint32_t pid, uint32_t tid, char *out, uint32_t room);
    uint32_t (*at)(uint32_t pid, uint32_t index);
};
void procfs_set_threads(const struct procfs_threads *t);

/* What path names there, if the process and the thread are: TASK_NONE
 * otherwise. */
struct task_path procfs_task(const char *path);
uint32_t procfs_thread_at(uint32_t pid, uint32_t index);

/* The longest link target: a path as `open` takes one. */
#define PROCFS_TARGET_MAX 256u

/* Whether `path` (after the /proc/<pid> translation) is a registered link. */
bool procfs_is_link(const char *path);

/* The target of the link at `path` into buf (not NUL-terminated): KERR_OK
 * with *got, KERR_NOENT when it is not a link, KERR_ACCES when hidden. */
int procfs_readlink(const char *path, char *buf, uint32_t max, uint32_t *got);

/* Fills `out` with the file at `path`, or returns KERR_NOENT. */
int procfs_generate(const char *path, char *out, uint32_t room, uint32_t *wrote);

/* Whether `path` is one of these, so the open path can route it without
 * generating anything. */
bool procfs_has(const char *path);

/* Lists the registered names under `/proc`, so that a directory read of it
 * answers rather than being empty. `index` walks from zero; NULL ends it. */
const char *procfs_name_at(uint32_t index);

/* The full path of the `index`th file, or NULL past the end: what a
 * directory listing of `/proc`, `/sys` and below is built from. */
const char *procfs_path_at(uint32_t index);

/* The longest path a per-process translation produces. */
#define PROCFS_PATH_MAX 128u

/* Per-process paths are served by the `/proc/self/...` generators, run with
 * `procfs_subject()` returning the pid (0 for the caller's own):
 *   /proc/<pid>/X                     -> /proc/self/X
 *   /proc/ps/by-pid/<pid>/X           -> /proc/self/ps/X
 *   /proc/ps/by-user/<uid>/<pid>/X    -> /proc/self/ps/X (only that uid's)
 * `uid_of` names a live pid's uid, UINT32_MAX for none; without it no
 * per-process path exists. */
void procfs_set_uid_of(uint32_t (*source)(uint32_t pid));

/* `name_of` names a live pid's program (`uproc.name`), NULL for none:
 *   /proc/ps/by-name/<name>/<pid>/X   -> /proc/self/ps/X (only that name) */
void procfs_set_name_of(const char *(*source)(uint32_t pid));
const char *procfs_name_of(uint32_t pid);
uint32_t procfs_subject(void);
uint32_t procfs_uid_of(uint32_t pid);

/* The translation above: the /proc/self path in out (PROCFS_PATH_MAX) and
 * the pid, or false when path is not a live process's. */
bool procfs_translate(const char *path, char *out, uint32_t *pid);

/* How many files are registered, and how many registrations a full table
 * refused (0 on a sound boot). */
uint32_t procfs_files(void);
uint32_t procfs_refused(void);

#endif
