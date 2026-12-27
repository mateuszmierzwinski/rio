/* file — descriptors, and what they can do.
 *
 * Until now this kernel had five *pseudo*-descriptors: three for the console
 * and two the netpoller asked for, each recognised by its number in a
 * `switch`. That was honest while nothing else could be opened, and it stops
 * being honest the moment a socket exists — a socket is a descriptor whose
 * readiness changes, and a number in a `switch` cannot be waited on.
 *
 * So: a table of descriptors, each pointing at an object with operations.
 * The set is deliberately small — read, write, poll, close — because that is
 * what the things this kernel has can do. There is no `seek`, because
 * nothing here is seekable; adding one later is a line in a struct rather
 * than a change of shape.
 *
 * **`poll` is the interesting one.** It reports what an object could do
 * *right now*, and it is what makes a real `epoll` possible: a runtime asks
 * the kernel to tell it when a socket becomes readable, and the only
 * honest way to answer is to ask the socket. A kernel that reports "no
 * events" for ever is one on which a network program waits for ever.
 */
#ifndef MINIKERN_KERNEL_FILE_H
#define MINIKERN_KERNEL_FILE_H

#include <stdbool.h>
#include <stdint.h>

#include "core/types.h"

/* How many descriptors a process may hold. Go opens a handful per
 * connection, and **64 was not enough for an SSH server**: QuokkaOS's sshd
 * holds a socket and several pipes per session, and the ninth of sixteen
 * concurrent logins failed with `pipe2: too many open files` (2026-12-16,
 * docs/STABILITY.md K7). 256 then was not enough for a browser: Firefox
 * moves descriptors to 256 and above when it starts a child, and holds more
 * than that by itself (2026-12-24, docs/ui/firefox-port.md). 1024 is Linux's
 * default soft limit; the table is 8 KB of a process. */
#define FD_MAX 1024u

/* How many files of each kind the **whole system** may have open — the
 * regular files being read, the files being written and the directories
 * (`fdobjects.c`'s pools). They were sized by `FD_MAX`, so all processes
 * together could hold 64 open files. Separate from it, because one is a
 * process's table and the other the machine's; ~830 KB at 512. 512 then
 * ran out under Firefox: each of its processes keeps some eighty libraries
 * open for their mappings, and the sixth could not load one ("Out of
 * memory", 2026-12-24). ~3.3 MB at 2048. */
#define FILES_MAX 2048u

/* epoll's readiness bits, which are Linux's values because they cross into
 * user space. */
#define EPOLLIN 0x001u
#define EPOLLPRI 0x002u
#define EPOLLOUT 0x004u
#define EPOLLERR 0x008u
#define EPOLLHUP 0x010u
#define EPOLLRDHUP 0x2000u
#define EPOLLET (1u << 31)

/* `open`'s status flags, of which only these matter here. */
#define O_RDONLY 0u
/* The access mode is the low two bits, and it is a *field* rather than a
 * set of flags: `O_RDONLY` is zero, so testing for it with a bitwise and
 * always succeeds. The mask is named so that no caller has to remember
 * that. */
#define O_ACCMODE 3u
#define O_WRONLY 1u
#define O_RDWR 2u
/* The generic ABI's values, which riscv64 uses. */
#define O_CREAT 0100u
#define O_EXCL 0200u
#define O_TRUNC 01000u
#define O_APPEND 02000u
#define O_NONBLOCK 0x800u
#define O_CLOEXEC 0x80000u
#define O_DIRECTORY 0200000u
#define O_NOFOLLOW 0400000u
#define O_PATH 010000000u

struct area;
struct file;

struct file_ops {
    /* What /proc/<pid>/fd calls an object that was not opened by a path:
     * "pipe:" and "socket:" get the file's serial ("pipe:[12]"), anything
     * else is used as it is. NULL: "anon_inode:[unknown]". */
    const char *kind;
    /* Negative returns are errno. A read of 0 means end of file; a
     * would-block is KERR_AGAIN, which is what a non-blocking caller
     * expects and what the netpoller is built around. */
    int32_t (*read)(struct file *f, void *buf, uint32_t n);
    int32_t (*write)(struct file *f, const void *buf, uint32_t n);
    /* What this object could do without blocking, as EPOLL* bits. NULL
     * means "always ready for everything", which is right for a console. */
    uint32_t (*poll)(struct file *f);
    /* Called when the last reference goes. NULL when there is nothing to
     * undo. */
    void (*release)(struct file *f);
    /* A device request. NULL means this object is not a device, and the
     * syscall answers `ENOTTY` — which is what a program checks to find out
     * whether its output is a terminal, so answering 0 instead would make
     * every pipe claim to be one. `arg` is a user pointer and belongs to the
     * implementation to validate. */
    int32_t (*ioctl)(struct file *f, uint32_t request, virt_t arg);
    /* `pread64` and `pwrite64`: at `off`, leaving the descriptor's own
     * offset where it was. `buf` is a user pointer, as for `read`. NULL
     * means the object has no positions (a pipe, a socket): `ESPIPE`. */
    int32_t (*pread)(struct file *f, void *buf, uint32_t n, uint64_t off);
    int32_t (*pwrite)(struct file *f, const void *buf, uint32_t n, uint64_t off);
    /* The frame behind the page at `offset` of a device that is mapped by
     * sharing its own memory (`MAP_SHARED` of a framebuffer). KERR_INVAL past
     * the device's end. The frame stays the device's: a mapping takes a
     * share of it (`mem_share_page`) and gives the share back, never the
     * frame. NULL means the object cannot be mapped shared, and `mmap`
     * refuses `MAP_SHARED` of it. */
    int32_t (*map_page)(struct file *f, uint64_t offset, phys_t *phys);
    /* The area that a mapping at `offset` is of, and where in it: a driver
     * whose buffers are areas (core/area.h) gives each a range of its offsets.
     * NULL for an offset that is none of them, which `map_page` is then asked
     * about. The mapping holds the area, not the descriptor. */
    struct area *(*map_area)(struct file *f, uint64_t offset, uint64_t *inside);
    /* A positional device's length, for `lseek(SEEK_END)`. Together with
     * `pread` it makes the device seekable, its position kept in the
     * descriptor (`struct file.pos`); NULL leaves `lseek` refusing it with
     * `ESPIPE`, which is right for a stream. */
    uint64_t (*size)(struct file *f);
    /* `ftruncate`, for an object without a path that can change its size. It
     * is then a regular file to `fstat`. NULL: it cannot. */
    int (*truncate)(struct file *f, uint64_t bytes);
    /* Called when a driver's device is opened, before the descriptor is
     * installed; an error refuses the open (`EBUSY` for a device one holder
     * at a time may have). NULL: every open is accepted. */
    int32_t (*open)(struct file *f);
};

struct file {
    const struct file_ops *ops;
    uint32_t refs;
    uint32_t flags;   /* O_NONBLOCK and friends */
    void *priv;       /* the object this descriptor is of */
    /* Bumped whenever readiness changes. An epoll waiter watches it so that
     * it can sleep rather than poll: a generation that has not moved means
     * nothing can have become ready. */
    uint32_t poll_gen;
    /* A positional device's offset: `read` and `write` start here and move
     * it, `lseek` sets it. Unused by objects that keep their own. */
    uint64_t pos;
    /* The resolved path it was opened by (allocated, freed with the file),
     * or NULL. It is the name at the open: a later rename or unlink does not
     * change it. */
    char *path;
    uint32_t serial; /* tells objects apart in /proc; both ends of a pipe share one */
    /* Holds of threads that were ended in the middle of a call, until they are
     * given back (`file_lost`). */
    struct file *next_lost;
    uint32_t lost_holds;
    /* References that regions being removed held, counted here until the set
     * of regions is whole again and they can be given back (`uspace.c`,
     * `files_going`): giving one back may sleep. */
    struct file *next_going;
    uint32_t going;
};

#define FD_USE_MAX 3u /* files one call acts on at most: two, and one to spare */

struct uproc;

/* Remembers the path f was opened by. Without memory for the copy the file
 * works and /proc names it by its kind. */
void file_set_path(struct file *f, const char *path);

/* What f is, for /proc/<pid>/fd: its path, or its kind and serial. Writes at
 * most room bytes and returns how many; 0 when it does not fit whole. */
uint32_t file_describe(const struct file *f, char *out, uint32_t room);

/* Closes every descriptor of the running process. */
void fd_reset(void);

/* Closes the ones marked close-on-exec, which is what `execve` does: the
 * table survives an exec, except for what a caller asked to be dropped. */
void fd_close_on_exec(void);

/* Gives `to` a copy of `from`'s table, sharing the files. Inheriting a
 * descriptor means sharing the file behind it — both processes then write to
 * the same console and read the same pipe. */
int fd_copy_table(struct uproc *to, const struct uproc *from);

/* Closes every descriptor `p` holds: what exiting does to its table. */
void fd_release_table(struct uproc *p);

/* Takes a file and gives it the lowest free descriptor. The file's reference
 * is transferred, **also on failure** (negative; KERR_MFILE when the table is
 * full): f is gone then, and the caller must not put it again. */
int fd_install(struct file *f);

/* Whether there is a descriptor free, for a call that would otherwise take
 * something from a queue and have nowhere to put it. */
bool fd_has_room(void);

/* The file a descriptor names, or NULL. Does not take a reference: the
 * caller is inside a syscall and holds the kernel lock, so the table cannot
 * change underneath it. */
struct file *fd_get(int32_t fd);

/* The same for a call that acts on it: the file stays until the call returns
 * (`fd_done`), also when another thread closes the descriptor meanwhile. **Any
 * call that may sleep, or let the kernel lock go, uses this.** `fd_get` is for
 * a look, and for `poll` and `epoll`, which look again after each sleep: a
 * watched file that they held would not close while they wait. */
struct file *fd_use(int32_t fd);

/* A call returns: gives back what `fd_use` held for this thread, and what
 * threads ended in the middle of a call held. May sleep, as a close may. */
void fd_done(void);

/* A thread that held f is gone, and its hold with it. Never sleeps. */
void file_lost(struct file *f);

/* Closes a descriptor. KERR_BADF when it was not open. */
int fd_close(int32_t fd);

/* Duplicates a descriptor into the lowest free one, for `dup`. */
int fd_dup(int32_t fd);

/* The same, at the lowest free one from `min` up (`F_DUPFD`): KERR_INVAL for
 * a min no descriptor can have. */
int fd_dup_from(int32_t fd, uint64_t min);

/* Duplicates onto a **chosen** descriptor, closing whatever was there. This
 * is what puts a pipe on descriptor 1 before an `exec`, and it is the reason
 * `dup2`/`dup3` exist at all. */
int fd_dup_to(int32_t from, int32_t to);

/* Descriptor fd's close-on-exec flag, which is the descriptor's and not
 * its file's: a dup'd copy starts without it. */
bool fd_cloexec(int32_t fd);
void fd_set_cloexec(int32_t fd, bool on);

/* Allocates a file with `ops` and `priv`. NULL when memory runs out. */
struct file *file_new(const struct file_ops *ops, void *priv, uint32_t flags);

struct file *file_get(struct file *f);
void file_put(struct file *f);

/* `n` references given back at once: the holds of threads that ended in
 * their sleep (`file_lost`). The file is released once, when they were all
 * it had — never released and then touched again, as a put per hold would
 * be if a count ever ran short. */
void file_put_many(struct file *f, uint32_t n);

/* Frees a file whose object never came to be: its `release` is not called. */
void file_discard(struct file *f);

/* Says that a file's readiness may have changed, so anything waiting on it
 * looks again. Called by whatever changed it — a packet arriving, a
 * connection completing — and **not** by the waiter, which is the whole
 * point: a waiter that polls cannot sleep. */
void file_readiness_changed(struct file *f);

/* The generation counter across every file, which an epoll waiter can
 * watch: if it has not moved, nothing has become ready. */
uint32_t file_readiness_generation(void);

/* What a file can do now, honouring a NULL `poll` as "ready". */
uint32_t file_poll(struct file *f);

#endif
