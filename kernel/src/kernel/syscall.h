/* syscall — the table, and what an unimplemented call does.
 *
 * RISC-V uses the **generic** Linux syscall numbers (`asm-generic/unistd`),
 * which is the modern set: one `mmap` taking byte offsets, one `lseek`, one
 * `fcntl`, one `stat`, one `futex`. The architecture this kernel migrated
 * from had `mmap2` with page offsets, `_llseek`, `fcntl64`, a 104-byte
 * `stat64` and a `futex_time64` beside the plain one — eight legacy shapes
 * that simply do not exist here.
 *
 * A table rather than a `switch`, because there will be dozens of entries
 * and each wants a name: **an unimplemented call is logged once, by number
 * and by name where one is known**, and that log is how the next thing a
 * program needs gets found. That is exactly how the ARM kernel was brought
 * up to running Go, one line of log at a time, and it is faster than reading
 * a runtime's source.
 */
#ifndef MINIKERN_KERNEL_SYSCALL_H
#define MINIKERN_KERNEL_SYSCALL_H

#include <stdbool.h>
#include <stdint.h>

#include "arch/riscv/trap.h"
#include "core/types.h"

/* The generic numbers this kernel knows about. Named here so the table and
 * the handlers cannot drift apart. */
#define SYS_GETCWD 17u
#define SYS_EVENTFD2 19u
#define SYS_EPOLL_CREATE1 20u
#define SYS_EPOLL_CTL 21u
#define SYS_EPOLL_PWAIT 22u
#define SYS_DUP 23u
#define SYS_DUP3 24u
#define SYS_FCNTL 25u
#define SYS_FLOCK 32u
#define SYS_IOCTL 29u
#define SYS_FACCESSAT 48u
#define SYS_OPENAT 56u
#define SYS_CLOSE 57u
#define SYS_PIPE2 59u
#define SYS_LSEEK 62u
#define SYS_READ 63u
#define SYS_WRITE 64u
#define SYS_WRITEV 66u
#define SYS_PREAD64 67u
#define SYS_SPLICE 76u
#define SYS_TEE 77u
#define SYS_READLINKAT 78u
#define SYS_FSTATAT 79u
#define SYS_FSTAT 80u
#define SYS_EXIT 93u
#define SYS_EXIT_GROUP 94u
#define SYS_SET_TID_ADDRESS 96u
#define SYS_FUTEX 98u
#define SYS_SET_ROBUST_LIST 99u
#define SYS_NANOSLEEP 101u
#define SYS_CLOCK_GETTIME 113u
#define SYS_SCHED_SETSCHEDULER 119u
#define SYS_SCHED_GETSCHEDULER 120u
#define SYS_SCHED_GET_PRIORITY_MAX 125u
#define SYS_SCHED_GET_PRIORITY_MIN 126u
#define SYS_SCHED_SETAFFINITY 122u
#define SYS_SCHED_GETAFFINITY 123u
#define SYS_SETPRIORITY 140u
#define SYS_GETPRIORITY 141u
#define SYS_SCHED_YIELD 124u
#define SYS_TGKILL 131u
#define SYS_SIGALTSTACK 132u
#define SYS_RT_SIGACTION 134u
#define SYS_RT_SIGPROCMASK 135u
#define SYS_RT_SIGRETURN 139u
/* Named here because `syscall_steps_over_ecall` must know it: a successful
 * `execve` sets `sepc` itself, and stepping over the `ecall` afterwards
 * starts the new program one instruction late. */
#define SYS_EXECVE 221u
#define SYS_UNAME 160u
#define SYS_GETRUSAGE 165u
#define SYS_PRCTL 167u
#define SYS_CAPGET 90u
#define SYS_CAPSET 91u
#define SYS_SECCOMP 277u
#define SYS_GETPID 172u
#define SYS_GETTID 178u
#define SYS_BRK 214u
#define SYS_MUNMAP 215u
#define SYS_MREMAP 216u
/* Puts back the pre-fix behaviour of keeping pages a program discarded, so
 * that the test of the guarantee can be shown to fail without it. */
void syscall_keep_discarded_pages(bool on);
/* Lets a mapping be writable and executable at once — the control for W^X,
 * which is otherwise refused (`minikern.allowwx`). */
void syscall_allow_write_and_execute(bool on);

#define SYS_SWAPON 224u
#define SYS_SWAPOFF 225u
#define SYS_CLONE 220u
#define SYS_MMAP 222u
#define SYS_MPROTECT 226u
#define SYS_MADVISE 233u
#define SYS_RSEQ 293u
#define SYS_PRLIMIT64 261u
#define SYS_GETRANDOM 278u
#define SYS_MEMFD_CREATE 279u
#define SYS_RISCV_HWPROBE 258u

/* A handler sees the frame and returns what goes in `a0`. Negative values
 * are errno, as user space expects. */
typedef int64_t (*syscall_fn)(struct trapframe *tf);

struct syscall_entry {
    uint32_t nr;
    const char *name;
    syscall_fn call;
};

/* Logs every call, by thread and by name, for the first `budget` of them —
 * bounded because a runtime makes hundreds a second and an unbounded trace
 * is its own denial of service on the console. */
void syscall_set_trace(uint32_t budget);

/* Logs every sleep with the duration it asked for. Separate from the call
 * trace because a sleep happens long after any sensible call budget. */
void syscall_trace_sleeps(bool on);

/* `minikern.callpid=<pid>`: only that process's calls spend the
 * `minikern.calls` budget, so a child can be traced past a busy parent. */
void syscall_set_trace_pid(uint32_t pid);

/* `minikern.exectrace`: each stage of every `execve`, timed — reading the
 * program, the other threads leaving their harts, the new image built. */
void sys_proc_trace_exec(bool on);
bool syscall_tracing_sleeps(void);

/* Logs every call that returns an error, however late it happens. A budget
 * cannot see a child process's first call; a failure filter can. */
void syscall_trace_errors(bool on);
/* The same without the failures a working program gets all day (EAGAIN,
 * ETIMEDOUT, EINTR, musl's stack probe), one line a call. */
void syscall_trace_errors_briefly(void);
bool syscall_tracing_errors(void);

/* Whether calls are being printed at all (a traced process or failing
 * calls): then every call goes the way that prints. */
bool syscall_tracing_calls(void);

/* Whether `tgkill` really raises a signal. Off drops it, which costs a
 * runtime its asynchronous preemption and nothing else. */
void syscall_allow_tgkill(bool on);

/* Makes every thread report thread id 1, which is what `gettid` did before
 * it was fixed — a lever for measuring what that cost rather than arguing
 * about it. See `sys_gettid`. */
void syscall_one_tid(bool on);

/* The socket domain's own table, in `sys_socket.c`, terminated by a zero
 * entry. A table per domain is how this grows without one file becoming the
 * place every syscall lives: the dispatcher searches the domains in turn,
 * and a new domain is a new file and one line here. */
extern const struct syscall_entry sys_socket_table[];

/* The process domain's table, in `sys_proc.c`: `clone`, `execve`, `wait4`. */
extern const struct syscall_entry sys_proc_table[];

/* `capget`, `capset`, `prctl` and `seccomp` — the calls whose purpose is to
 * reduce what a process may do (`kernel/sys_priv.c`). */
extern const struct syscall_entry sys_priv_table[];

/* A thread's own calls: `futex`, `set_tid_address`, `exit`
 * (`kernel/sys_thread.c`). */
extern const struct syscall_entry sys_thread_table[];

/* How futex calls ended since boot: `/proc/futexes`. */
struct futex_counts {
    uint64_t waits, waits_not_needed; /* the word had changed already: EAGAIN */
    uint64_t wakes, wakes_of_nobody;
};
void sys_thread_futex_counts(struct futex_counts *out);

/* The clocks, the sleeps, the interval timer, time used and `getrandom`
 * (`kernel/sys_time.c`). */
extern const struct syscall_entry sys_time_table[];

/* A `struct rusage` written to a user address: KERR_FAULT or 0. The second
 * form is a whole process's, for `wait4`. */
struct uproc;
int64_t syscall_put_rusage(virt_t at, uint64_t user_ns, uint64_t sys_ns, uint64_t rss);
int64_t syscall_put_rusage_of(virt_t at, const struct uproc *p);

/* Whether the running process may send signo to target (core/sigperm.h):
 * the one question `kill`, `tkill` and `tgkill` ask. */
struct uproc;
bool syscall_may_signal(const struct uproc *target, uint32_t signo);

/* What an exit status keeps of its argument. */
#define SYSCALL_EXIT_CODE_MASK 0xffu

/* The calling thread's id, as `gettid` reports it (`minikern.onetid`
 * included). */
int64_t syscall_current_tid(void);

/* A `struct timespec` at a user address as nanoseconds: KERR_FAULT, or
 * KERR_INVAL for a negative time or a nanosecond part that is not one. */
int syscall_read_timespec(virt_t at, uint64_t *ns);

/* The monotonic deadline for an absolute time, on the wall clock when
 * realtime. A wall-clock time moves with the epoch; one already past is
 * now. */
uint64_t syscall_absolute_deadline(bool realtime, uint64_t at);

/* Says how long a call is about to sleep, under the sleep trace. */
void syscall_trace_sleep(const char *what, uint64_t ns);

/* A cloned thread, which the process domain's `clone` calls for the
 * `CLONE_THREAD` case. */
int64_t syscall_clone_thread(struct trapframe *tf);

/* Descriptors and transfers (`kernel/sys_io.c`), and what files are
 * (`kernel/sys_stat.c`). */
extern const struct syscall_entry sys_io_table[];
extern const struct syscall_entry sys_stat_table[];

/* The machine, the limits and the rest a program asks about itself
 * (`kernel/sys_info.c`). */
extern const struct syscall_entry sys_info_table[];

/* Priorities and scheduling policies (`kernel/sys_sched.c`). */
extern const struct syscall_entry sys_sched_table[];

/* The path `execve` was given (SYSCALL_PATH_MAX bytes of room), as the
 * file it runs: from the working directory when relative, every link
 * followed. */
int syscall_program_path(char *path);

/* Reads the dynamic loader the program in `files` names, following links and
 * asking for execute permission, into files->interp (NULL when it names
 * none). The caller frees it with the image. */
struct exec_files;
int syscall_read_interpreter(struct exec_files *files);

/* The longest path a call takes, its terminator included. */
#define SYSCALL_PATH_MAX 256u

/* A *at call's path from its arguments: copied in, resolved against the
 * descriptor or the working directory, and its last link followed when asked.
 * `path` holds SYSCALL_PATH_MAX bytes. */
int syscall_path_at(struct trapframe *tf, uint32_t dirfd_argno, uint32_t argno, char *path,
                    bool follow);

/* Resolves an absolute path in place, following symbolic links all the way,
 * the last component included (`room` is the buffer's size). */
int syscall_follow_last_link(char *path, uint32_t room);

/* An absolute path in the kernel's own buffer of SYSCALL_PATH_MAX bytes, resolved in place; `follow` as
 * `syscall_path_at`'s. */
int syscall_resolve(char *path, bool follow);

/* Links met that were /proc's or another filesystem's (see `any_readlink`): a count that only grows. */
uint64_t syscall_links_of_elsewhere(void);

/* Plain opens for reading answered from what the last open of the path found (`minikern.noopenskept` is
 * the control), and how many were. */
void syscall_keep_opens(bool on);
uint64_t syscall_opens_from_memory(void);

/* Dispatches one call. Returns true when it was handled — which includes
 * being handled by returning an error. False only for `exit`, which does
 * not return at all. */
bool syscall_dispatch(struct trapframe *tf);

/* Whether the caller should advance `sepc` past the `ecall` after this
 * call. False for `rt_sigreturn`, which has replaced `sepc` with the
 * interrupted instruction's address. */
bool syscall_steps_over_ecall(const struct trapframe *tf);

/* How many calls have been made, and how many were refused as
 * unimplemented. The second number is the one to watch while bringing a
 * runtime up. */
uint64_t syscall_count(void);

/* Calls of number `nr` since boot (0 for a number past SYSCALL_COUNTED),
 * and its name ("?" when there is no such call). */
#define SYSCALL_COUNTED 512u
uint64_t syscall_calls_of(uint64_t nr);
const char *syscall_name(uint64_t nr);

/* `/proc/syscalls`: for every call made since boot, a line "name count
 * total_us max_us" — time from entry to return, sleeps included (4 KiB is
 * all a /proc file holds, hence the short form). */
uint32_t syscall_times_file(char *out, uint32_t room);
/* `/proc/syscalls` written: "1" times every call from now on, "0" stops (they are always counted). */
int32_t syscall_times_write(const char *text, uint32_t n);

/* /proc/spacecalls: what the last address-space calls asked for, counted by process, call and length
 * (core/spacelog.h): a program that maps the same lengths every frame shows as the largest counts. */
uint32_t syscall_space_file(char *out, uint32_t room);

/* Argument accessors. The generic convention: the number in `a7`, arguments
 * in `a0`..`a5`, the result in `a0`. Named so a handler reads as the
 * syscall it implements rather than as register arithmetic. */
static inline uint64_t sysarg(const struct trapframe *tf, uint32_t n) {
    return tf->x[10u + n]; /* a0 is x10 */
}

/* Resolves a path the way a syscall would — joining a relative one onto the
 * working directory — and stats it. For the board self-test, which runs in
 * the kernel and has no syscall layer to go through; the join is the part
 * worth testing, since without it a working directory is a stored string. */
int syscall_resolve_for_test(const char *given, uint32_t *mode, uint64_t *size, uint32_t *nlink);

/* Installs what `mount` calls for a filesystem type (fstype, source,
 * target, the option string — "" when none was given); the composition
 * root's, since the transports live above here. */
void syscall_set_mount_hook(int (*hook)(const char *fstype, const char *source,
                                        const char *target, const char *data));

#endif
