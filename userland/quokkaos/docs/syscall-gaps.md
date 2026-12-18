# The syscall gap report, before any init code

Checked against the kernel's own dispatch tables in
`kernel/src/kernel/*.c`, not against documentation.
Every line below was established by looking the name up in the table.

## Settled without a question: the control channel

**`AF_UNIX` is implemented, stream and datagram**, with `socket`, `bind`,
`listen`, `accept4`, `connect`, `sendmsg`, `recvmsg` and `getsockname` all in
the table. So `rc`'s control channel is a Unix socket and there is nothing to
propose or ask about. `socketpair` is absent, which init does not need: it can
pair a parent and child with `pipe2`, which is present.

`epoll_ctl` and `epoll_pwait` are present while `ppoll` and `pselect6` are
not. That is the right way round for Go: the runtime's netpoller is built on
epoll, so blocking reads, accepts and timers work. **This is not theory — a
2.4 MB static Go binary serving HTTP over TCP has already run on the board**,
which settles the runtime, `net`, and most of `os` in one observation.

## The blocking gap: closed

**Implemented since this report was written, and proved on the board against
a real `mkfs.xfs` image** (`fswrite: a symlink round trips`, `a long target
is refused`, `readlink refuses a file`, `a rename moves a name`).

| Syscall | State |
|---|---|
| `symlinkat` | **implemented** — a LOCAL-format XFS symlink, target in the inode's literal area |
| `readlinkat` | **implemented** — and writes no terminator, which is `readlink(2)`'s contract |
| `linkat` | **implemented** — XFS had hard links already; they were never exposed. `EXDEV` across volumes |
| `renameat2` | **implemented** at flags zero; `RENAME_NOREPLACE` and `RENAME_EXCHANGE` are refused rather than ignored, because a caller that asked not to replace and got a replacement has lost a file |

So `rc enable`, `disable`, `mask` and `unmask`, instances, broken-symlink
detection and log rotation are all implementable as specified. The original
text is kept below because the reasoning is what justified doing it in the
kernel rather than substituting marker files.

### Why it was done in the kernel

The design rests on them.

*Enabled* **means** a symlink in
`/etc/runlevels/<level>/`; an instance **is** a symlink
(`net.eth0.toml -> net.toml`); and "a broken symlink is logged loudly" is a
required behaviour. `rc enable`, `disable`, `mask` and `unmask` are specified
as symlink edits and nothing else.

So this is not a detail to degrade gracefully around — without it, four of
the eleven `rc` subcommands have no implementation and the runlevel model has
no on-disk form. Two ways forward:

1. **Implement the three syscalls and XFS symlink inodes.** The spec then
   holds exactly as written, and the capability is permanent — a symlink is
   not an init-specific need. This is the recommendation: QuokkaOS is meant
   to carry a userland, and a userland without symlinks is a lasting wound.
2. **Represent enablement as marker files.** No kernel work, but it
   contradicts the spec's own wording, and the first package manager or
   `/etc/localtime` would ask for symlinks again.

## Also absent, with what each one costs

| Syscall | What is affected | Degradation |
|---|---|---|
| `lseek`, `ftruncate`, `truncate`, `pread64`, `pwrite64` | trimming a log in place | Append-only writing works; trimming does not. **Rotation no longer needs it**: `renameat2` is implemented, so a log moves aside rather than being truncated, which is the mechanism the size cap now uses |
| ~~`fchmodat`, `fchownat`~~ | `dirs = ["/run/httpd:0750:www"]` | **Implemented.** `xfs_chmod` and `xfs_chown`, proved on the board against a real `mkfs.xfs` image — including that a `chmod` cannot change the file type, which is the check that stops a caller turning a file into a directory. `flags` is refused rather than ignored, since `AT_SYMLINK_NOFOLLOW` changes which inode is affected |
| ~~`setgroups`~~, `setresuid`, `setregid` | dropping privilege for `user = "www"` | **`setgroups` and `getgroups` are implemented**, so a drop is now a drop: `setuid`/`setgid` left the supplementary groups alone, which meant a process that had been root kept root's groups and everything they open. `size` zero clears them, which is the case a service dropping to an unprivileged account actually wants. `setresuid`/`setregid` remain absent and are not needed by this design |
| ~~`reboot`~~ | the `shutdown` runlevel | **Implemented**, through the firmware's SRST extension: `RESTART` is a cold reset and `POWER_OFF` is a shutdown, and they are different requests because a board that goes dark when told to restart needs someone to walk to it. Linux's magic numbers are checked rather than ignored — that is what they are for — and any other command is refused by name rather than quietly powering the machine off |
| `faccessid`/`faccessat`, `newfstatat` | permission pre-checks | `newfstatat` **is** present, which is what the `env_file` 0600-and-root check needs, so secrets handling is implementable. `faccessat` is absent and not needed |
| `chdir`, `fchdir`, `getcwd`, `umask`, `utimensat`, `uname`, `sysinfo`, `times`, `getrusage` | small conveniences | Each is avoidable: absolute paths everywhere, explicit modes on create, no timestamp setting, and no system-info reporting in `rc list` |
| `signalfd4`, `timerfd_create`, `setitimer` | signal delivery style | `rt_sigaction`, `rt_sigprocmask`, `rt_sigreturn` and `sigaltstack` are present, as are `kill` and `tgkill`, so Go's own signal handling has what it needs. The file-descriptor styles are absent and are not required |

## What this means for the order of work

Everything that is pure logic — parsing, the environment merge and its
`${VAR}` rules, instance resolution, graph building, `provide` resolution,
cycle detection, level ordering, mask handling, restart backoff and
crash-loop arithmetic — is host-testable now and depends on none of the gaps.
That is the bulk of the correctness surface and where the unit tests live.

What touches the gaps is narrower than it first appears: symlink reading and
writing (blocking, above), log rotation (needs `rename` or `ftruncate`), and
the `:mode:user` part of `dirs` (needs `fchmodat`/`fchownat`).

**Nothing here is marked done. This report is deliverable 1 and claims only
to have read the table.**
