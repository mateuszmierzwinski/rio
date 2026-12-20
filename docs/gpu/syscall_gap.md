# System calls: what Mesa and musl use, and what minikern has (plan B0.3)

Made by `tools/linux/trace_summary.py`; run it again after adding a call. "Needed by Mesa" is the ladder T1-T5 on the
Linux oracle with Debian's glibc, so a few rows are glibc's own (`rseq`, `clone3`); on minikern the same Mesa runs on
musl. That a name is in the table says it exists, not that it is right: the contract tests in `tests/userland` say that.

| syscall | needed by | status |
|---|---|---|
| `brk` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `clock_gettime` | musl programs | yes (sys_time.c) |
| `clone` | musl programs | yes (sys_proc.c) |
| `clone3` | Mesa, T1-T5 (glibc oracle) | no: ENOSYS, and glibc and musl fall back to clone |
| `close` | Mesa, T1-T5 (glibc oracle), musl programs | yes (sys_io.c) |
| `execve` | Mesa, T1-T5 (glibc oracle) | yes (sys_proc.c) |
| `exit` | Mesa, T1-T5 (glibc oracle), musl programs | yes (sys_thread.c) |
| `exit_group` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `faccessat` | Mesa, T1-T5 (glibc oracle) | yes (sys_stat.c) |
| `fcntl` | musl programs | yes (sys_io.c) |
| `fstat` | Mesa, T1-T5 (glibc oracle), musl programs | yes (sys_stat.c) |
| `futex` | Mesa, T1-T5 (glibc oracle), musl programs | yes (sys_thread.c) |
| `getdents64` | Mesa, T1-T5 (glibc oracle) | yes (syscall.c) |
| `getegid` | Mesa, T1-T5 (glibc oracle) | yes (sys_proc.c) |
| `geteuid` | Mesa, T1-T5 (glibc oracle) | yes (sys_proc.c) |
| `getgid` | Mesa, T1-T5 (glibc oracle) | yes (sys_proc.c) |
| `getpid` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `getrandom` | Mesa, T1-T5 (glibc oracle) | yes (sys_time.c) |
| `gettid` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `getuid` | Mesa, T1-T5 (glibc oracle) | yes (sys_proc.c) |
| `ioctl` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `madvise` | Mesa, T1-T5 (glibc oracle) | yes (syscall.c) |
| `membarrier` | musl programs | yes (sys_info.c) |
| `mmap` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `mprotect` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `munmap` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `nanosleep` | musl programs | yes (sys_time.c) |
| `newfstatat` | Mesa, T1-T5 (glibc oracle) | yes (sys_stat.c) |
| `openat` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `prctl` | Mesa, T1-T5 (glibc oracle) | yes (sys_priv.c) |
| `prlimit64` | Mesa, T1-T5 (glibc oracle) | yes (sys_info.c) |
| `read` | Mesa, T1-T5 (glibc oracle), musl programs | yes (sys_io.c) |
| `readlinkat` | Mesa, T1-T5 (glibc oracle) | yes (syscall.c) |
| `riscv_hwprobe` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `rseq` | Mesa, T1-T5 (glibc oracle) | accepted, does nothing (syscall.c) |
| `rt_sigaction` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `rt_sigprocmask` | Mesa, T1-T5 (glibc oracle), musl programs | yes (syscall.c) |
| `sched_getaffinity` | Mesa, T1-T5 (glibc oracle) | yes (sys_info.c) |
| `sched_setaffinity` | Mesa, T1-T5 (glibc oracle) | yes (sys_info.c) |
| `sched_setscheduler` | Mesa, T1-T5 (glibc oracle) | yes (sys_sched.c) |
| `sched_yield` | musl programs | yes (syscall.c) |
| `set_robust_list` | Mesa, T1-T5 (glibc oracle) | accepted, does nothing (syscall.c) |
| `set_tid_address` | Mesa, T1-T5 (glibc oracle), musl programs | yes (sys_thread.c) |
| `setpriority` | Mesa, T1-T5 (glibc oracle) | yes (sys_sched.c) |
| `statfs` | Mesa, T1-T5 (glibc oracle) | yes (syscall.c) |
| `sysinfo` | Mesa, T1-T5 (glibc oracle) | yes (sys_info.c) |
| `tkill` | musl programs | yes (sys_thread.c) |
| `write` | Mesa, T1-T5 (glibc oracle) | yes (sys_io.c) |
| `writev` | musl programs | yes (sys_io.c) |

Not used by any of it, so not needed for the GPU work: `eventfd2`, `timerfd_*`, `memfd_create`, `epoll_*`, SysV IPC,
PRIME descriptor passing. (2026-12-20: Khronos' tests do use `memfd_create` and PRIME, and minikern has both since then.)
