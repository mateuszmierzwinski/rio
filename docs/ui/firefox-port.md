# Firefox on RIO: the port, and how to repeat it for a new release

Plan rows E4.10 (Firefox on GTK and Wayland) and E4.16 (Firefox on RIO's own windows). Matt's goal of
2026-12-24: *Firefox running on the board using the OS's native calls, not the GTK/Wayland bridge.*

This document is the record of the port **and the procedure for the next Firefox release**. Each stage says
what was done, what it needed from the kernel and the userland, and what to do again when the version
changes. It is kept current while the work goes on; a stage not yet reached says so.

## 1. The stages

| Stage | What it proves | State |
|---|---|---|
| 0. Probe | What minikern lacks for Firefox at all, found with a Firefox known to work on Linux | a page from the network is drawn headless (2026-12-24); rows 11 to 14 open |
| 1. Our build | Firefox built from source for riscv64 musl by a recipe of ours | built and running on the board (2026-12-24) |
| 2. Native windows | Firefox's headless backend given RIO windows: frames and input through displayd's protocol, no GTK or Wayland call | **works** (2026-12-24): the browser window; its tabs are the desktop's (2026-12-25); pop-ups not yet |

One unknown at a time (CLAUDE.md, ground rules): stage 0 keeps Firefox fixed and varies only the kernel;
stage 1 keeps the kernel fixed and varies the build; stage 2 changes Firefox's own code.

## 2. Stage 0: the probe

**The binary.** Alpine Linux ships Firefox for riscv64 musl, the board's own ABI. It is used unchanged as
the known-good program; it is not what RIO ships.

| Item | Value (2026-12-24) |
|---|---|
| Source | Alpine v3.23, `community/riscv64`, package `firefox` 151.0.3-r0 (MPL-2.0) |
| Fetched with | Alpine's `apk.static` 3.0.15 (x86-64) into `.cache/ports/alpine/root` (gitignored) |
| Size | 140 packages, 550 MiB unpacked; Firefox's directory is 236 MiB, the 76 libraries it needs 32 MiB |

**How it is fetched and laid out** (repeat as written for another version: change `v3.23`):

```sh
cd .cache/ports/alpine
R=https://dl-cdn.alpinelinux.org/alpine/v3.23
tool/sbin/apk.static --arch riscv64 --root $PWD/root --initdb --usermode --no-scripts --allow-untrusted \
    -X $R/main -X $R/community add firefox font-dejavu
```

Only what Firefox loads goes to the board: every file of `usr/lib/firefox`, and the libraries reached from
their `NEEDED` entries, each copied under its soname into one directory. **NSS loads its modules by name
when it starts**, so no `NEEDED` entry leads to them: `libsoftokn3.so`, `libfreeblpriv3.so`, `libfreebl3.so`,
`libnssckbi.so`, `libnsssysinit.so` and what they need (`libsqlite3.so.0`) are copied as well. Without them
every HTTPS connection is torn down as it is made (`failed to initialize NSS with codes -5977 -5925` under
`MOZ_LOG=pipnss:4`), and nothing else says why. Three are left out on purpose:
`libwayland-client`, `-cursor` and `-egl`, because the board's own carry RIO's transport over kernel ports
and Alpine's would look for a socket that does not exist. Alpine's musl is left out too: the board's
`/lib/ld-musl-riscv64.so.1` is the same musl 1.2.5.

On the board: `/opt/alpine/lib` (the libraries) and `/opt/alpine/firefox`.

Beside the libraries, two things of Alpine's are data and go where the libraries look for them:
`usr/share/icu/<version>/icudt<NN>l.dat` (ICU's data: without it Firefox stops with
`ICU4CLibrary::Initialize() failed`). The board's own GTK data (schemas, xkb, fonts) serves Alpine's GTK.

**How it is started** (from a shell on the board; the sound area's and the Wayland port's policy name
programs by path, so `/etc/rio/areas.d/40-wayland.conf` on the board got
`send=/opt/alpine/firefox/firefox send=/opt/alpine/firefox/firefox-bin`, the previous file kept beside it):

```sh
cd /opt/alpine/firefox
export LD_LIBRARY_PATH=/opt/alpine/firefox:/opt/alpine/lib HOME=/root XDG_RUNTIME_DIR=/tmp/xdg
export MOZ_CRASHREPORTER_DISABLE=1          # so a crash is the kernel's to report (below)
./firefox --headless --no-remote --screenshot /tmp/ffshot.png about:license    # no display at all
WAYLAND_DISPLAY=wayland-0 MOZ_ENABLE_WAYLAND=1 GDK_BACKEND=wayland ./firefox --no-remote about:blank
```

`--headless` is the probe that matters for the goal: it runs the whole engine (processes, IPC, network,
layout, software rendering) through Firefox's own `widget/headless`, with no GTK window and no Wayland.
That backend is also the model for stage 2: the smallest widget backend Firefox has.

**How a failure is read.** Three instruments, all in the kernel since 2026-12-24:

| Instrument | What it gives |
|---|---|
| The fatal-fault report (console, and `/var/log/kernel.0.log`) | For a process a fault's signal ends: the cause, `pc` and `ra` as an offset into their mapping with the mapping's file offset, and any text an argument register points at, directly or through one pointer |
| `echo 2 > /proc/callerrors` (root; `1` for every failure, `0` off) | Every refused system call on the console, without the refusals a working program gets all day (EAGAIN, ETIMEDOUT, EINTR, musl's stack probe by `mremap`) |
| `syscall: N is not implemented` (console, once a number) | Calls the kernel does not have |

The console is the serial line (`nc 192.168.86.29 2323`, which replays its last 8 KB; to keep a whole run,
`tail -f /dev/null | nc ... > file` before the program is started: `nc` leaves when its input ends).

*Reading a Firefox crash.* Firefox ends itself on purpose (`MOZ_CRASH`, `MOZ_RELEASE_ASSERT`) by a store
to address 0 after putting the reason's address in `gMozCrashReason`; the line number is in `a0` or `a1`.
The report's last line then reads, for example,
`a2 points at "MOZ_RELEASE_ASSERT(mHandle.IsValid() && mMapping.IsValid())"`. When no text is found, the
place is: `pc`'s offset into the mapping, plus the mapping's file offset, plus (for libxul's text) 0x1000,
is the address to give `riscv64-linux-musl-objdump -d --start-address=...` on `libxul.so`.

**What the kernel and the userland lacked**, in the order met. "Fix" names the commit; an open row is
work still to do.

| # | Symptom | Cause | Fix |
|---|---|---|---|
| 1 | `Error: no DISPLAY environment variable specified` | Firefox takes Wayland only when `WAYLAND_DISPLAY` is set; RIO's libwayland needs no name | set it to anything (`wayland-0`) |
| 2 | `wl_shm_pool: failed mremap`, GTK cannot open the display | kernel: a shared file mapping grown once by `mremap` could not be grown again (the grown part was a region of its own). GTK's cursor pool grows four times | kernel, 2026-12-24 (`vma_grow`); `tests/userland/memfd` grows one four times |
| 3 | `MOZ_RELEASE_ASSERT(GetSubcompositor())` | displayd has no `wl_subcompositor`; Firefox's Wayland widget requires it | open: belongs to the GTK/Wayland route (stage 1), not needed headless or native |
| 4 | `ICU4CLibrary::Initialize() failed` | ICU's data file not on the board | copied (above); a build of ours links ICU's data in |
| 5 | `MOZ_RELEASE_ASSERT(mHandle.IsValid() && mMapping.IsValid())` | shared memory: Firefox uses a memfd only if it can be opened again read-only through `/proc/self/fd/N`, and falls back to `shm_open`, for which RIO has no memory-backed `/dev/shm` | kernel, 2026-12-24 (`memfd_reopen`): the read-only description refuses writes, truncation, new seals and writable mappings (`mprotect` included) |
| 6 | `IPDL protocol error: File handle not found in message!`, `Failed to launch tab subprocess` | kernel: no descriptor passing over unix sockets (`SCM_RIGHTS`), and `sendmsg` sent only its first buffer. All of Firefox's IPC is `sendmsg` with descriptors on a `socketpair` | kernel, 2026-12-24 (`kernel/unix_rights.h`): files in flight, every buffer of `sendmsg`/`recvmsg`, MSG_CTRUNC, MSG_CMSG_CLOEXEC, a limit on files in flight a user and a collector for sockets nothing can reach; a unix socket that is O_NONBLOCK no longer waits for room. `tests/userland/unixfd` |
| 6a | a content process stops at start with `mmap(PROT_READ\|WRITE\|EXEC)` EACCES | the kernel's W^X rule (never writable and executable at once); Firefox's content processes ask for such memory for the JIT unless told not to | no kernel change: the pref `javascript.options.content_process_write_protect_code` set true (`browser/defaults/preferences/rio.js` beside Firefox). **A build of ours sets this default** |
| 6b | `fcntl(F_DUPFD, 256)` EINVAL when a child is started | a process could hold 256 descriptors; Firefox moves descriptors above that | kernel, 2026-12-24: `FD_MAX` 1024, Linux's default soft limit |
| 6c | a child cannot load a library: `Error loading shared library ...: Out of memory` | the machine's pool of open disk files (512) ran out: each Firefox process keeps some eighty libraries open for their mappings | kernel, 2026-12-24: `FILES_MAX` 2048 |
| 6d | every connection that the server finishes first is dropped (`OnSocketReady outFlags=33`, then `cond=80004004`) | kernel: `poll` said POLLHUP on a TCP socket as soon as the peer had sent its FIN; Linux says it only when both ways are shut, and POLLRDHUP for the peer's FIN | kernel, 2026-12-24 (`tcp_poll`, `tcp_test`) |
| 7 | `fcntl(F_ADD_SEALS)` with `F_SEAL_FUTURE_WRITE` refused (EINVAL) | not kept by the kernel yet; Firefox goes on without | open, small |
| 8 | `fallocate` on a disk file: EOPNOTSUPP | only memfds have it | open; SQLite and the cache ask for it and go on |
| 9 | `syscall: 434`, `213`, `44`, `223` not implemented | `pidfd_open`, `readahead`, `fstatfs`, `fadvise64` | open; Firefox falls back for each (SIGCHLD for the first) |
| 11 | a network page is never fetched | two causes. NSS's modules were not on the board (above: the probe's own fault). And Firefox takes HTTP/3 (QUIC over UDP) for a site that offers it; what QUIC needs of UDP sockets here is not yet looked at | the modules copied; HTTP/3 open, `network.http.http3.enable` false meanwhile |
| 12 | `Failed to launch tab subprocess @FSC::SFNS::Send` | the fork server's route did not work (its socket was closed when the parent sent) | works since the kernel fixes of 2026-12-24 (tried again 2026-12-25): `dom.ipc.forkserver.enable` true in `rio.js` |
| 13 | a process ends with SIGILL, one start in a few, and our own build at every start (`illegal instruction`, while memory at the pc holds a sound instruction: the kernel's report says both) | kernel: a file's page was mapped zeroed and filled afterwards, and fetching the file's bytes could wait for the disk in between. Another thread of the process that came to the page meanwhile ran or read zeroes | kernel, 2026-12-24 (`back_file_page`): the frame is filled, and the harts' instruction caches told, before it is mapped; 2 MiB file pages the same |
| 14 | each process reads all of `libxul.so` (235 MB in our build) for itself; a start takes minutes | kernel: a private file mapping was a copy of the whole file for each open, with no cache shared between processes | kernel, 2026-12-24 (plan K5.1, `kernel/filecache.h`): read once, shared, kept until a program wants the memory. A start to the seventh process: 103 s cold, 83 s warm (`refs/minikern/2026-12-24-filesystem-cache.txt`). With the cache's pages mapped and not copied (K5.2): 67 s cold, 59 s warm, and 0.3 GB less memory in use. What is left of a start is processor time under the kernel's lock |
| 10 | `/proc/<pid>/maps` cut at 4 KiB and without file names | `PROCFS_MAX_BYTES`; regions do not record a path | open; Firefox's own crash reporter and profiler read it |
| 15 | with Firefox open and idle every hart is busy (load 17 to 20, 1% idle), nearly all of it kernel time | kernel: `epoll_pwait` returned 0 at any readiness change anywhere and after 10 ms of a wait "for ever", so Firefox's ~30 polling threads came back for nothing 9,400 times a second; `poll` looked again every 1 ms for each waiting thread. The kernel's one lock was held 80% of the time and the other harts spun for it | kernel, 2026-12-24: both wait in the kernel until what they watch is ready, the time is up or a signal comes (EINTR); the look-again slice is 50 ms, a net only, and the console wakes pollers too. `tests/userland/pollwait`. Idle Firefox: about 55% idle (section 4, "What it costs") |
| 16 | minutes of 50 disk writes a second after every start, each holding the kernel's lock 6 ms | Firefox: telemetry's search categories, an 8.5 MB SQLite database filled at each start (and its other databases, opened in WAL mode, fail with `NS_ERROR_STORAGE_IOERR`: a shared writable mapping of a disk file is refused, row 17) | prefs: telemetry off (`userland/ui/firefox/rio.js`) |
| 17 | `Could not open connection to …sqlite: NS_ERROR_STORAGE_IOERR` in Firefox's log | kernel: `MAP_SHARED` with `PROT_WRITE` of a disk file is ENODEV (no page cache to share), which SQLite's WAL index (`-shm`) needs | kernel, 2026-12-24 (`kernel/filepages.h`): a shared mapping of a disk file maps the page cache's pages, the same ones `read` and `write` use, written to the file at the last unmap, `fsync`, `msync` and `sync`. `tests/userland/sharedmap` runs SQLite's own sequence. With a page open the log has no `STORAGE_IOERR` |
| 18 | `RWLOCK STUCK … asked by` lines during a start | kernel: the root volume's lock is waited for over 5 s while five processes read `libxul.so` (row 14) | open, with row 14 |

Not faults, though the trace shows them: `prctl(PR_SET_VMA)` EINVAL (naming anonymous mappings: Linux
without that option answers the same), `membarrier(PRIVATE_EXPEDITED)` EPERM before a registration (as
Linux), `readlinkat` EINVAL on what is no link, `mremap` EINVAL at the end of musl's stack probe.

**Where the probe stands (2026-12-24).** Headless, Firefox 151 on minikern on the board:

| Page | Drawn by | Time | Evidence |
|---|---|---|---|
| `about:mozilla` | the parent process | 51 s | `refs/ui/2026-12-24-firefox-headless-on-minikern.png` |
| `file:///tmp/t.html` with a script | a content process | 2 min | (the script's "42" in the picture) |
| `https://example.com/` | a content process; the name resolved, TCP, TLS 1.3, HTTP/2 | 1 min 49 s | `refs/ui/2026-12-24-firefox-headless-https-example-com.png` |

The boxes in the last picture are scripts the board has no font for. Each run starts from an empty
profile. Not yet repeatable every time: one run in several ends with a child's SIGILL (row 13).

**The settings** are `userland/ui/firefox/rio.js`, installed as
`browser/defaults/preferences/rio.js` beside the program (the probe's and our build's alike):

```js
pref("javascript.options.content_process_write_protect_code", true);  // row 6a: stays, a build of ours has it
pref("dom.ipc.forkserver.enable", true);                               // row 12: children come from the fork server
pref("network.http.http3.enable", false);                              // row 11: until QUIC is looked at
pref("layers.gpu-process.enabled", false);                             // stage 2: the compositor stays with the window
// and telemetry off (row 16)
```

**Two things that cost an hour each and are no fault of the kernel.** A profile left by a Firefox that was
killed makes the next one start twice and fail (`RenderCompositorSWGL failed mapping default framebuffer`):
give each run a fresh one, `--profile /tmp/ffprof` on an empty directory. And Firefox's own log is the
instrument for the network: `MOZ_LOG=nsHostResolver:4,nsSocketTransport:4,nsHttp:3,timestamp
MOZ_LOG_FILE=/tmp/moz.log`.

## 3. Stage 1: our own build

**Why a build of ours at all.** The native windows are code inside `libxul.so`; Alpine's binary cannot be
given them. The build is a cross-build on the workstation (x86-64) for riscv64 musl.

**What it is built from and with** (all under `.cache/ports/`, gitignored; nothing here needs root):

| Piece | Where it comes from | Note |
|---|---|---|
| Firefox source | `ftp.mozilla.org/pub/firefox/releases/<version>/source/firefox-<version>.source.tar.xz` | the version Alpine ships, so its patches apply: 151.0.3 |
| Patches | Alpine's `community/firefox` (aports, branch `3.23-stable`): the musl and riscv64 ones | fetched by the recipe, not copied into this repository |
| Compiler | the workstation's clang and lld, `--target=riscv64-alpine-linux-musl` | Firefox builds with clang only |
| Target libraries and headers | Alpine's `-dev` packages unpacked into `.cache/ports/alpine/root` by `apk.static`, used as the sysroot | the same libraries the probe already runs with on the board (`/opt/alpine/lib`) |
| Rust | the toolchain under `.cache/rust`, target `riscv64gc-unknown-linux-musl` | |
| Host tools | Node.js (a release tarball from nodejs.org, unpacked), `cbindgen` (`cargo install`), Python 3 | Node.js is a build-time tool of this third-party build only |

**The recipe** is `userland/ui/firefox/build_firefox.sh` (`fetch`, `configure`, `build`, `package`, or all
four). What had to be done beyond Alpine's own patches, each found by a failure of the first runs:

| What failed | Why | What the recipe does |
|---|---|---|
| `Don't know how to translate x86_64-pc-linux-gnu for rustc` | a newer rustc lists target triplets `rust.configure` cannot all map; and Alpine's `fix-rust-target.patch` names one target for host and target alike, which a cross-build cannot use | leaves that patch out and names both: `RIO_RUST_HOST`, `RIO_RUST_TARGET` |
| `icu-i18n >= 78.1` not met | Alpine 3.23 has ICU 76 (and a patch of its own to allow it) | no `--with-system-icu`: Firefox's own ICU, data linked in (and the data file of stage 0 is not needed) |
| `use of undeclared identifier 'COUNT'` in `webrender_ffi_generated.h` | cbindgen newer than the one this Firefox was made with writes headers it rejects | installs exactly the version `taskcluster/kinds/fetch/toolchains.yml` names |
| `glslopt`: `typedef redefinition ... once_flag` | the host's glibc (2.43) has C23's `once_flag` and `call_once` in `<stdlib.h>`; the shader optimiser, built for the host, defines its own | renames the optimiser's own in its header |
| mach refuses or misbehaves on Python 3.14 | `mach` knows Python up to 3.12 | runs it with `python3.12` |
| a build after generated headers were deleted by hand: `No rule to make ...ffi_generated.h` | the generated headers have stamps make goes by | never delete them: remove the object directory and build again |

The build is the GTK toolkit's (`cairo-gtk3-wayland`): on Linux that is the toolkit the headless backend
is part of.

## 4. Stage 2: windows of RIO's own

**The design.** Firefox has a widget backend that needs no window system: `widget/headless`. With
`--headless` the whole browser runs on it, its own chrome (tabs, the address bar) included, and GTK never
opens a display: the probe's pictures were made that way. What it lacks is somewhere to show its frames
and somebody to give it input. The native backend adds exactly those two, through `libui` and displayd's
window protocol (`userland/ui/protocol/window_proto.h`), with no GTK or Wayland call on the way:

| Firefox side (`widget/headless`) | RIO side |
|---|---|
| a top-level `HeadlessWidget` is made, resized, titled, destroyed | `ui_window_open`, `ui_window_resize`, `REQ_TITLE`, `ui_window_close` |
| the compositor asks the widget where to draw (`StartRemoteDrawingInRegion`) and says when it is done | the window's pixels in the shared surface area (premultiplied ARGB), then `ui_damage` |
| the widget dispatches mouse, wheel and key events | a thread reads `ui_next_event` and hands each to the main thread as the widget's own event |
| the desktop's look (light, dark, the shade) | `EV_LOOK` to Firefox's theme (`prefers-color-scheme`) |

GTK stays linked for what is not a window (font and theme lookups Firefox makes of it on Linux); it draws
and receives nothing. Taking it out of the link as well is a later step of the same stage.

**Where it is (2026-12-24): it works.** Our build of Firefox 151.0.3 runs on the board in a window of
RIO's desktop: the desktop's tab carries the page's title, Firefox draws its own tab strip, toolbar and the
page into the window, the pointer and the keys reach it (the address bar is clicked, an address typed,
Return pressed, the page loads), the zoom box resizes it to the screen and it lays itself out again.
`refs/ui/2026-12-24-firefox-native-window.png` (https://example.com) and
`refs/ui/2026-12-24-firefox-native-window-navigated.png`.

| Piece | Where |
|---|---|
| RIO's side: the window client, free of Gecko | `userland/ui/firefox/src/rio_window.{c,h}`; by itself, `test/rio_window_demo.c` |
| Firefox's side: `widget/headless` shown in a RIO window, fed its input | `userland/ui/firefox/patches/0001-headless-widget-rio-windows.patch` |
| The browser's tabs as the window's own small tabs: the script | `userland/ui/firefox/rio.cfg`, named by `autoconfig.js` |

**To install and run it:**

```sh
# on the workstation
userland/ui/firefox/build_firefox.sh                    # hours the first time
scp -r .cache/ports/firefox/obj-rio/dist/firefox root@<board>:/opt/rio/
# on the board: the libraries it links (Alpine's, stage 0) are in /opt/alpine/lib
#   /opt/rio/firefox/browser/defaults/preferences/rio.js    a copy of userland/ui/firefox/rio.js
#   /opt/rio/firefox/rio.cfg and /opt/rio/firefox/defaults/pref/autoconfig.js    copies of userland/ui/firefox's
#   /etc/rio/areas.d/30-windows.conf: rw=/opt/rio/firefox/firefox rw=/opt/rio/firefox/firefox-bin on each line,
#       then areactl -dir /etc/rio/areas.d   (a line naming a program not on the disk is refused whole:
#       add the path when Firefox is installed, not before)
cd /opt/rio/firefox
LD_LIBRARY_PATH=/opt/rio/firefox:/opt/alpine/lib XDG_RUNTIME_DIR=/tmp/xdg \
MOZ_RIO=1 MOZ_HEADLESS_WIDTH=1280 MOZ_HEADLESS_HEIGHT=720 \
    ./firefox --headless --no-remote --profile <an empty directory> https://example.com/
```

`MOZ_RIO=1` with `--headless` is the switch: the headless widget is the backend, and a top-level widget
gets a RIO window. `MOZ_HEADLESS_WIDTH`/`HEIGHT` tell Firefox the screen's size.

**What compiling the patch taught** (one hour-long build stopped on it): inside `nsIWidget`, `Modifiers`
is the widget's own enum, not `mozilla::Modifiers`: say which.

**What it costs (2026-12-24, the board's four harts, Firefox open on `https://example.com/` and left alone).**
Before rows 15 and 16: load 17 to 20, 1% idle, for as long as it ran. With `clock_gettime` answered without the
kernel lock as well (plan K7.1, `refs/minikern/2026-12-24-calls-without-the-lock.txt`): load about 1, 71% idle,
the lock held 39% of the time. The figures that follow are from before K7.1: load about 1.4, 55% idle, 2% in
programs and the rest in the kernel, of which most is harts waiting for the kernel's one lock (held 47% of the
time). An idle desktop without Firefox is 93% idle. What holds the lock then, by `/proc/klocksites`: timer
interrupts (1,700 a second, 66 us each against 7 us without Firefox), threads being resumed, 4,000
`clock_gettime` a second, `futex`, `poll`, `read`. That is the next thing to take apart, and it is the
kernel's (one lock, and what a wake costs), not Firefox's.

**A page with much around it (2026-12-24, `https://onet.pl`).** It loads and draws
(`refs/ui/2026-12-24-firefox-onet.png`), and while it loads the board is saturated: at first 0% idle, 83% of
all time in the kernel, load 25. The cost was the kernel's, common to every lock hold: what a thread switch
and a return to a program cost (the clock read through the firmware, the timer set at each switch, the thread
table walked for a count). `refs/minikern/2026-12-24-switch-cost-and-shared-files.txt` has each cause and its
measure. With pollers woken only for the files they watch (plan K8.1) the same load makes a fifth of the
thread switches, the load average is about 4 and programs get a third of the processors' time instead of a
tenth. File reads and writes go through a page cache since then (K5.3, K6.1 in part:
`refs/minikern/2026-12-24-page-cache.txt`): a write is 19 times faster for the program. **A cold start and
load of this page did not get shorter by it** (about 190 s to a quiet board, before and after, measured like
for like): during a start the kernel's time is in names, not contents. A `stat` costs 1.3 ms and an `open`
0.7 ms, because each walks its path through directory blocks the filesystem's 64-block cache no longer has.
Names are kept in memory since (K5.5, `refs/minikern/2026-12-24-names-and-blocks.txt`): a `stat` is 72 to
94 us, the kernel's time over a cold load fell by a fifth, and the load ends 10 s sooner (189 s). What bounds
it now is Firefox's own work, about 350 s of processor time for a start and this page, and the one lock.

**Why the desktop stood still under it (2026-12-25, `https://www.youtube.com`).** With a page as heavy as this
the pointer and the keys froze for seconds. The cause was not the processors being busy but the kernel's one lock
being held: by `fsync` for up to 1.9 s, by the flusher for 2.9 s, by an `open` for 70 ms (filesystem work that
finds all its blocks in memory never waited, so never let go), and for 9.4 ms every second by the timer
interrupt. `refs/minikern/2026-12-25-lock-holds-under-a-browser.txt` has the measurements and the changes
(plan K4.2, K5.6, K8.3): the longest hold is 29 ms now (a process's end), a thread that wakes every 10 ms is at
worst 14 ms late (4 ms in the real-time class, where the input thread and displayd now run), and a futex wake
that finds nobody takes no lock (1.5 million of them in four minutes; Firefox's sandboxed processes included,
once their seccomp filters were run on that path). **The fork server is on** (`dom.ipc.forkserver.enable`,
section 2's row 12): it works since the kernel fixes of 2026-12-24, and without it each new content process
was a fork of the parent, 50 ms in one hold of the lock. Kernel time is still 44% of all time under this load,
most of it harts waiting for the lock.

**What its writes cost (2026-12-25, plan K5.7).** With the lock no longer held for seconds, `fsync` was a fifth
of the kernel lock's time under the same page: Firefox's SQLite databases are appended to and synced all the
time. Six things in the filesystem's write path were cut (`refs/minikern/2026-12-25-write-path.txt`): the
longest `fsync` went from 1.76 s to 0.21 s, the average from 20 ms to 6 ms, and programs get 31% of the
processors where they had 24%. Making and removing a file is still about 1 ms each and is now the largest part
(SQLite's journals are made and removed for every transaction). A cold load of onet.pl is not the measure it
was: the page is heavier than on 2026-12-24 (the same file has the same script's figures for both kernels on
one day).

**Settings that cost less (2026-12-25, `rio.js`'s second half).** No AV1 (a site then offers VP9, which libvpx
decodes at a third of the cost), no probing for a hardware decoder, thirty frames a second, the cache in
memory, the session saved once a minute, the new tab page without sponsored tiles and stories, nothing
fetched before it is asked for, no accessibility engine. Measured on the YouTube front page for four minutes
from a fresh boot and an empty profile: the kernel's share of the processors 50% to 44%, idle 15% to 21%.

**An empty profile is the dear case, and it was what every measurement here used.** On its first start
Firefox fills its Remote Settings database (`storage/permanent/chrome/idb/...rsegmnoittet-es.sqlite`) record by
record: 125 opens a second, 7,600 files made and removed and 4,600 `fsync`s in four minutes. That is where the
kernel's 44% is. The same page on a profile that has been started once: programs 28%, the kernel 7%, idle
66% of the processors, 47 `fsync`s. So the figures above are a first start's; a profile kept between starts
(`/root/.rio-firefox`, what `rio-firefox` uses) pays it once.

**(Superseded below, "YouTube, and JavaScript's compilers".) Open: a YouTube video does not start.** The watch page loads and the player stays at 0:00 on its spinner.
The media log shows the VP9 decoder made (libvpx, in the RDD process) and an Opus source buffer added, and no
data ever appended: the page's script is waiting for something, not found yet. Two things found on the way:
the kernel's TCP ignored the peer's MSS (fixed: `kernel/CLAUDE.md`; it broke every Wikimedia host), and
Firefox says it can play AAC (`audio/mp4; codecs="mp4a.40.2"`) though no AAC decoder is on the board (it
needs the system's ffmpeg, which is not installed).

**How such a cost is found** (repeat for the next program that keeps the board busy): `head -1 /proc/stat`
twice says user or kernel time; `/proc/klock` twice says how long the lock is held and waited for;
`/proc/syscalls` twice says which calls and how many; `echo 1 > /proc/klocksites` (root), wait,
`sort -k4 -n -r /proc/klocksites` says who held it (tag `0x1000` + the call's number,
`0x8000000000000005` the timer) and `sort -k3 -n -r /proc/klockphases` where inside the holds the time went
(`0x30000000`.. a thread being resumed, `0x2035` the way back to a program). When every kind of hold costs
about the same, the cost is in what they share. Never leave `/proc/callerrors` at 1 while measuring: each
refused call is a console line under the lock. A call that returns nothing thousands of times a second is
a wait that does not wait.

**The browser's tabs are the desktop's (2026-12-25).** Firefox drew a strip of tabs of its own under the
window's tab; on RIO the tab row is the desktop's, and a program's tabs go beside the window's own (the
terminal's do). Now Firefox's do too (`refs/ui/2026-12-25-firefox-native-tabs.png`): its strip is hidden,
each tab is a small tab of the window with its title, the selected one lit, and the "+" after them opens a
new one. Three pieces:

| Piece | What it does |
|---|---|
| `rio_window_tab()` and `RIO_TAB` in `rio_window.{c,h}` | displayd's `REQ_TAB` and `EV_TAB` (`window_proto.h`): up to eight small tabs a window |
| `RioTabsObserver`, `SetRioTab`, `OnRioTab` in the widget's patch | hears the observer topic `rio-tab` (subject: the browser window; data: `<index> <0 gone, 1 shown, 2 active> <title>`) and sets the tab; sends `rio-tab-pressed` (subject: the window; data: the index, or 8 for the "+", with ` close` after it for a tab's close box) when the desktop reports a press |
| `rio.cfg` (Firefox's autoconfig: a script run with full rights at start, named by `defaults/pref/autoconfig.js`) | hides `#TabsToolbar`, tells the widget the tabs at every `TabOpen`, `TabClose`, `TabSelect`, `TabAttrModified`, `TabMove`, and selects or opens a tab when one is pressed |

The script is a file beside the program, not part of the build: a change to it needs no build, only a new
start. The active small tab has a close box since later the same day (`REQ_TAB`'s `h`, `EV_TAB`'s `y`; the
script's `removeTab`). What it does not have: more than eight tabs show the eight that end with the selected
one; a label holds 23 bytes. **What it taught:** a
script's `window` reaches a C++ observer as the *inner* window (`nsPIDOMWindowInner`), not the proxy:
query for both, or `WidgetUtils::DOMWindowToWidget` is handed nothing and says nothing.

**Pop-ups, the look, the Menu (2026-12-25, later).** Firefox's menus, panels and tips are widgets of their own
(`WindowType::Popup`) and had no window: now each gets a pop-up of the desktop's when it is shown
(`refs/ui/2026-12-25-firefox-popup.png`).

| Piece | What it does |
|---|---|
| `REQ_POPUP` in `window_proto.h`, `create_popup` in displayd's `clients.c` | a bare window (no tab, no frame) placed by its program from its own window's top left, on top; keys meant for it go to its window; no task in the panel |
| `rio_window_open_popup()` | its pixels come from a free part of the connection's surface. Since 2026-12-26 the surface is 32 MiB (it was 8) and every open window and pop-up has a part of its own, found first-fit (`room_of`): a second browser window has pop-ups and can be resized (`refs/ui/2026-12-26-firefox-second-window-popup.png`), and a 1080p window fits. Before, a window had one half and its pop-ups or next size the other |
| `OpenRioPopup`, `RioOwner`, `RollUpPopups` in the widget's patch | opened at `Show(true)`, closed at `Show(false)`, closed and opened again when moved or resized; a press in the window that is not in a pop-up rolls the open ones up (`nsIRollupListener`), which is the widget code's job on every platform |

With it: the desktop's light or dark goes to Firefox as `ui.systemUsesDarkTheme` (`FollowRioLook`, at a window's
opening and at every `RIO_LOOK`); the window opens no larger than the screen shows; `rio-firefox` (now in the
repository) takes the screen's size from `/proc/display`; and the desktop's Menu has Firefox
(`refs/ui/2026-12-25-menu-firefox.png`).

**YouTube, and JavaScript's compilers (2026-12-25).** A video did not start: the page stayed half drawn and
the player never appended a byte, though its request was answered with data. The media pipeline was not it (a
plain WebM plays), nor the network. With `javascript.options.ion` false the page draws and the video plays
(`refs/ui/2026-12-25-firefox-youtube.png`), but not every time; with `baselinejit` false as well it played
every time. **It is Firefox's, not the kernel's**: the
same binary, run on Linux 7.3.9 on this board from RIO's own root (`tools/linux/boot_board.sh linux`, the root
mounted read-only and Firefox run in a chroot of it), fails the same way with the compilers on and plays with
them off. Before that was tried the kernel was read for it and nothing found (the instruction cache is flushed
on every hart at `riscv_flush_icache`, at a page made executable and at a file's page first mapped; signal
frames keep the floating-point registers; a reservation is dropped at a thread switch; the main stack is the
8 MiB it says), yesterday's kernel fails alike, and one thing was put right on the way: `riscv_hwprobe` said
the processor had no extensions at all, and says Zba and Zbb now (it changed nothing here). So: SpiderMonkey's
riscv64 code generator in 151, or this build of it (clang, cross). Which tier, tried twice each on RIO: the
baseline JIT alone fails, Ion with it fails, the regular expressions' compiler alone plays.

**It is this build, and it is the baseline interpreter (later the same day).** Alpine's own package of the same
151.0.3 source, run on RIO beside ours through the same test, plays with every compiler on, twice of twice. And
in our build, with both compilers on and only `javascript.options.blinterp` false, YouTube plays, three times of
three headless and in the desktop's window: so `rio.js` sets that one preference and leaves the compilers on.
What it gives: a warmed profile's second start on YouTube's front page takes 15% of the four processors for
programs over four minutes, against 42% with the compilers off (76% idle against 46%).

What the difference between the two builds is, is not found. Ruled out, each by a run of the same test
(`MOZ_LOG=MediaSource:4`, a watch page, appends counted after four minutes):

| Tried | Result |
|---|---|
| the kernel (the same binary on Linux 7.3.9) | fails alike |
| our preferences (Alpine's file in place of `rio.js`), `rio.cfg` and `autoconfig.js` taken away | fails alike |
| Alpine's `omni.ja` (both) with our `libxul.so` | fails alike |
| the widget's patch taken off and rebuilt | fails alike |
| clang 21.1.8 (LLVM's release; Alpine used 21.1.2) in place of Fedora's 22.1.8, a whole build | fails alike |
| `js/src` and its directories at `-O0`, and with `-ftrivial-auto-var-init=pattern` | fails alike |
| Alpine's allocator (`LD_PRELOAD` of its `libscudo.so`) | fails alike |
| off-thread baseline compilation off (`offthread_compilation_strategy` 0), JIT hints off, the fork server off, WebAssembly off | fails alike |
| `--enable-update-channel=release`, `--enable-packed-relative-relocs` and `--enable-ffmpeg` added (with clang 21), a whole build | fails alike |
| `--enable-official-branding` added to those (an experiment on the board only, never installed: the branding is Mozilla's trademark) | plays once in three: **the fault is not there every time** |
| HTTP/3 off (`network.http.http3.enable` false; Alpine's test copy had it so), every tier on | fails alike |
| the baseline interpreter off, both compilers on | **plays** |
| both compilers off, the baseline interpreter on | plays |

And SpiderMonkey's own tests do not show it: the recipe builds the JS shell now (`--enable-js-shell`,
`obj-rio/dist/bin/js`), and 3,959 of `js/src/jit-test`'s tests, run on the board with `--baseline-eager --no-ion`
and again with the default thresholds, end as they do in the plain interpreter (one differs, a nested `eval`
that runs out of stack sooner). The media log says where the page stops: the player makes its `SourceBuffer` and
no `appendBuffer` ever follows, so its own script never gets, or never accepts, the media it asked for. What is
left that differs between the builds: `--with-system-icu` (with Alpine's ICU 76 patch) and the Rust toolchain.
**What the last row says matters more than which option it was**: a build that plays once and fails twice has
a fault that depends on timing, not a wrong instruction that is always there, and the two branding
directories differ in nothing a page can see (update preferences, the name "Nightly"). So "Alpine's plays four
of four" and "ours fails" may be two rates of one race, moved by how fast each build runs, and the baseline
interpreter off may only be a third rate. That setting's count, the same evening: with nothing else running it
played seven times of seven headless (and in the window, and in the sound and long-film runs); **beside a second
Firefox that was itself on YouTube it played once in three**, and the two that failed were stalls, not
slowness (no media appended after seven minutes). So a busy machine can still meet the fault: the page then
shows the player with nothing playing, and a reload starts it again.

**What the fault was, and the move to Firefox 153 (2026-12-26).** A failing run's content process stops
finishing events on its main thread (`MOZ_LOG=events:1`: one `EXEC` with no `DONE`, for the rest of the run),
which is why the page stayed half drawn and the player's queued `addsourcebuffer` events were never delivered.
The thread is running, not waiting: the kernel debugger's `thread <tid>` gave its program counter and return
address, and they are `js::jit::Assembler::jumpChainTargetAt` called in a loop — SpiderMonkey's riscv64
assembler walking a label's chain of unresolved branches that has become a cycle. It hits when a particular
function is compiled, which depends on what the page ran before: hence "not every time", and hence every
build variant tried above made no difference. Upstream reworked this code after 151 (`nextInstrOffset` that
reserves room for new branch deadlines; bug 2041360's ten parts, "missing veneer pool blocks", fixed in 153;
bug 1900697 is the same walk crashing); the series does not apply to 151 (26 of 89 hunks). So the port moved
to **153.9.0esr**, the extended-support release that has the fixes: it plays with every tier on six runs of
six headless and in the desktop's window (`refs/ui/2026-12-26-firefox-153-youtube.png`), and `rio.js` no
longer turns the baseline interpreter off. What the move took is in the checklist below; the 151 install is
kept on the board as `/opt/rio/firefox.prev-151`.
What it costs, like for like (the same watch page headless, a profile warmed by one run, every process's CPU
time over 200 s): 153 with every tier on 241 s, 151 with the baseline interpreter off 285 s. And what the
desktop feels while 153 plays a 60-frames-a-second film in its window: a thread of displayd's class wakes
0.15 ms late on average and 4.3 ms at worst (`refs/minikern/2026-12-26-responsive-under-a-film.txt`).

**What the fault is not (2026-12-26).** The network delivers: in a failing run the player's one streaming request
(`POST …/videoplayback`, `application/vnd.yt-ump`, chunked) is answered 200 and 549 KiB of it reach the parent
process (`MOZ_LOG=nsHttp:3`), and no `appendBuffer` follows. A page of our own that fetches a stream of the
same size and shape, reads it by `getReader()` or whole by `arrayBuffer()`, and sums every byte through a
`Uint8Array` and a `DataView` inside an async generator, is right at every checkpoint with every tier on; so is
its loop alone in the JS shell. (That page first stalled for every setting: it was served from the board over
127.0.0.1, and that was the kernel, a blocking `send` that slept after a short write, fixed the same day and
nothing to do with YouTube.) What is left is in the player's own script between the bytes and the append. A newer Firefox is still the first
thing to try; the next is a build with those options.

A long 60-frames-a-second film stopped after about a minute with YouTube's own "Something went wrong" while
the compilers were off (not tried again since); a short one plays to its end.

**Fonts for other scripts (2026-12-25).** The board had Inter and Go's fonts only, so Chinese, Arabic and the
like were boxes. `build_firefox.sh fonts` fetches Alpine's Noto packages and keeps Noto Sans regular and bold
for CJK, Arabic, Hebrew, Devanagari, Bengali, Tamil, Thai, Georgian and Armenian (19 files, 40 MiB, never
committed); they go to the board's `/usr/share/fonts/noto`, where fontconfig already looks
(`refs/ui/2026-12-25-firefox-fonts.png`).

**The clipboard (2026-12-25).** The desktop had none. It is one UTF-8 text in a named area,
`core.servers.display.clipboard` (64 KiB; `areas.d/30-windows.conf` names the window programs as members), with
no server between: who copies writes it, who pastes reads it, and a count that is odd while it is written tells
a reader whether its copy is whole (`clipboard_put`, `clipboard_take`). `rio-clip get` and `rio-clip put` do it
from a shell. In the widget's patch `HeadlessClipboard` puts the plain text of a copy there and, before it
answers for the global clipboard, takes what another program put since. Tried on the board both ways: the
address bar's text copied in Firefox read by `rio-clip`, and `rio-clip`'s text pasted into Firefox. The
terminal pastes from it (Control+Shift+V, the first 4 KiB); it has no selection to copy yet, and the files
window does not use it.

**The pointer's shape (2026-12-25).** `SetCursor` in the widget's patch asks the desktop for the arrow, the
text bar (`eCursor_select`, `eCursor_vertical_text`) or the hand (`eCursor_hyperlink`) by `REQ_CURSOR`
(`rio_window_pointer`, sent only when it changes); displayd shows the shape of the window under the pointer
over its content, the arrow over its tab row, over the desktop and while a window is dragged
(`clients_pointer_shape`, `cursor_picture`). Every other cursor Firefox names is the arrow for now.

| Windows, frames, input | RIO's protocol (`rio_window`) | done | |
| Tabs | the desktop's small tabs | done 2026-12-25 | |
| Pop-ups: menus, the address bar's list, tooltips, selects | the desktop's pop-ups (`REQ_POPUP`) | done 2026-12-25 | |
| Light and dark | the desktop's look as `ui.systemUsesDarkTheme` | done 2026-12-25; the accent colour not yet | small |
| The pointer's shape | the desktop's (`REQ_CURSOR`): arrow, text bar, hand | done 2026-12-25; resize, wait and the rest are the arrow | small |
| The screen's size | the start script reads `/proc/display` | done 2026-12-25 | |
| GTK 3, GDK, Pango, Cairo, ATK, gdk-pixbuf, GIO, GLib | linked for font and theme lookups and the file chooser; 12 libraries a process | a build without `widget/gtk` (Firefox has no such configuration: a toolkit of our own in `widget/`) | high in start time and memory, large |
| X11 and xcb (13 libraries) | linked because `widget/gtk` names them; never called | gone with the row above | with it |
| D-Bus | linked; no bus on RIO, every call fails | tried 2026-12-26: `--disable-dbus --disable-necko-wifi` builds and plays YouTube, `libxul.so` needs 51 libraries instead of 52, and `libdbus` is still mapped in every process through GTK's own dependencies; nothing gained until GTK goes, so the shipped build keeps the flag as it was | none by itself |
| The file chooser | the desktop's Files window, asked to choose (`rio-files -choose`) | done 2026-12-26: opening a file, saving under a name, choosing a folder; several files at once and the page's file-type filters are not there | small |
| The clipboard | the desktop's, text (`userland/ui/protocol/clipboard.h`) | done 2026-12-25; HTML and pictures stay inside Firefox, where both paste since 2026-12-26 (no other program of the desktop takes either) | small |
| Fonts | fontconfig and FreeType, Alpine's, with Alpine's font files | the desktop's fonts through the same two libraries: only their configuration | small |
| Sound | RIO's own libpulse to soundd (cubeb's pulse backend, in the parent process) | done 2026-12-25: the sound area's policy (`areas.d/10-audio.conf`) did not name `/opt/rio/firefox/firefox`, so every stream failed with "couldn't init pulse's context" and pages played silently | none |
| Drawing | WebRender in software (SWGL), every pixel on the processors | the GPU: OpenGL ES 3.1 through Zink runs on RIO since 2026-12-25 (`tests/gpu/gl`, `refs/minikern/2026-12-25-gl-through-zink.txt`), but a frame read back into the window's shared memory costs 39 ms at 1280x640, so it waits for windows that are GPU buffers shown with no copy (plan E2.3) | the largest single gain, and not before E2.3 |
| Video | software decoders (libvpx, dav1d, ffvpx) | the JH7110's hardware decoder has no driver in RIO | large |
| Between its processes | unix sockets with descriptors passed, memfd shared memory | as it is: the kernel has both, and ports and areas would mean rewriting Firefox's IPC | none |
| Starting processes | its fork server (on since 2026-12-25) | as it is | done |
| Storage | SQLite on files: a journal made and removed a transaction, `fsync` | as it is; the cost is the kernel's to cut (K5.7) | |
| The sandbox | seccomp filters | as it is: the kernel has them | none |

**The file chooser is the desktop's Files (2026-12-26).** Firefox's GTK picker refuses to open without a display
(`NS_ERROR_NOT_AVAILABLE`), so "Browse..." on a page, Save Page As and every other chooser did nothing. With no
display, `nsFilePicker::Open` now starts `/usr/bin/rio-files -choose open|save|folder -name <default> <folder>` on
a background thread and reads its one line of output, the path chosen (nothing, and exit 1, when its window is
closed or Escape is pressed); the answer goes back on the main thread through the picker's usual `DoneCommon`.
`patches/0002-file-picker-asks-rio-files.patch` is the whole change, in `widget/gtk/nsFilePicker.{cpp,h}`. In
Files a file is chosen by a double click, Return or the foot's button, and the name to save under is typed.
Checked on the board: a page's file input reads the chosen file (name and size), and Control+S saves the page
under the typed name (`refs/ui/2026-12-26-firefox-file-chooser.png`). **A replaced `/usr/bin/rio-files` needs
`areactl -dir /etc/rio/areas.d`** before it may open a window ("Permission denied" otherwise). Not there:
choosing several files at once (one is given), and the page's filters (every file is shown).

**A copied picture pastes (2026-12-26).** The headless clipboard kept text and HTML and dropped everything
else, so Copy Image, or a page's `navigator.clipboard.write` of a picture, left nothing to paste. It keeps a
copied image now, encoded once as PNG (`HeadlessClipboardData::SetPNG`, `KeepImage` in `HeadlessClipboard.cpp`),
and gives it to a paste that asks for `image/png`. It stays inside Firefox: the desktop's clipboard is text, and
no other program of the desktop takes a picture. Checked on the board with a page that copies a 40x30 picture and
reads the paste back: `pasted image/png 40x30`.

**On the GPU (2026-12-26, then behind `RIO_FIREFOX_GPU=1`, the default since 2026-12-27; plan E2.3, E2.4).** WebRender can draw with OpenGL ES
(Zink over the PowerVR Vulkan driver, `/opt/rio/gl/lib`) straight into the window, with no copy between the GPU
and the desktop:

- **The window keeps two pictures in its part of the surface** (`rio_window.c`, `rio_use_gpu`), each starting on
  a page. The kernel gives each as a dma-buf (`NAMEDAREA_IOC_GPU_PART` on the surface area's descriptor: a part
  of a named area as a GPU buffer, `kernel/namedarea.h`). Mesa ignores an import's offset, which is why the
  kernel hands out the part and not the whole area.
- **`RenderCompositorRio`** (`gfx/webrender_bindings/`, patch 0003) makes each an EGL image, a texture and a
  framebuffer object, binds the one the desktop does not show before WebRender draws, and after `glFinish` tells
  the desktop to show it (`REQ_SHOW`) with the rectangle that changed. WebRender is told the buffer is two
  frames old, so it draws what changed in the last two.
- **displayd** asks the kernel to drop the rows the GPU drew from the caches (`NAMEDAREA_IOC_FRESH`), copies the
  changed rectangle (the picture is XRGB: its fourth byte is no alpha, and blending by it took 100 ms a frame),
  and leaves out the shadow and glass its body hides.
- What it took besides: the EGL configuration may be an off-screen one (the surfaceless display has no window
  configurations); hardware compositing is not refused for headless when the switch is set; and **threads made
  by the GL library get 2 MiB of stack** (`pthread_setattr_default_np` at graphics start-up): musl's default is
  128 KiB and the PowerVR driver's `pvr_queue_transfer` keeps 383 KiB in one frame, on Zink's flush thread. The
  kernel's report of a dying program now names the thread and the mapping at the fault, which is how that was
  found.
- The start script sets the environment unless `RIO_FIREFOX_GPU` is 0 (`MOZ_WEBRENDER=1`, the Mesa variables,
  the library path). **Off by default**: see what is left.
- **Measured** (the YouTube page of a 60 fps film, 1280x720, a minute): Firefox 37 s of CPU where software
  drawing takes 51 s; displayd 0.4 s where it takes 1.4 s; 2 frames of 1,209 late. A page that changes two boxes
  shows them in the right places (`refs/ui/2026-12-26-firefox-on-the-gpu.png`).
- **Video plays on it.** A local 1080p 60 fps VP9 file with Opus audio plays, its picture and the page's
  text right (the changed rectangle WebRender reports counts rows from the top, as the picture does: an
  earlier version flipped it, and two lines of text and the toolbar's icons were never composed).
- **What is left before it can be the default.** *A browser killed in the middle of GPU work left the GPU
  hung* until a reboot, once ("pvr: starting the GPU anew: no job ends" every minute, and every later start
  stalled at its first GL call). *The first start on a new profile compiles shaders for many seconds.* Pop-ups,
  resizing and a second window were only tried briefly.
- **The video unit's frames reach the compositor with no copy** (2026-12-27,
  `patches/0007-video-unit-frames-reach-the-compositor-with-no-copy.patch` and the decoder in 0006). The
  first version copied each frame out of the unit's memory and split its chroma (17.5 ms a 1080p frame), and
  the compositor uploaded it again. Now a frame is a `DMABufSurfaceYUV` over the unit's own memory
  (`VPU_IOC_FRAME_GPU`: luma as R8, chroma as GR88, two planes of one buffer) and goes to WebRender as it lies.
  - **What it cost before and after, 1080p:** making the picture 17.5 ms a frame, now 0.2; the browser's
    parent process (its compositor) 126% of a processor, now 55 to 69%. YouTube, which measured that and
    served 240p, now serves 480p and 720p to the same page (the LTT video, two minutes: no skipped key
    frames; the decoder begun anew only where YouTube changed the size).
  - **One surface a frame of the unit, kept on both sides.** Importing a buffer into GL is dear on this GPU,
    and Firefox makes a new surface, and a new import, for every picture it is sent. The decoder makes one
    surface for each of the unit's frames and uses it for every picture that lands there
    (`RioVideoUnitDecoder::SurfaceOf`); the compositor keeps the surface it built from the first description
    with that number and answers later ones with it (`KeptSurfaces` in `DMABufSurface.cpp`, only under
    `MOZ_RIO` and only for surfaces that carry a use count), so each frame of the unit is imported once.
    A kept surface nobody named for three seconds is let go on the render thread.
  - **A frame goes back to the unit when no process uses it.** Firefox's own count across processes says so
    (`IsGlobalRefSet`, as its VA-API pool does it); each texture host that shows a kept surface counts one use.
  - **What went wrong on the way, each found on the board:**
    - *The parent process died at the first frame*: Firefox's table of GPU-buffer formats tells the other
      processes when it is first made, which must be on the main thread; on Linux that is start-up, here it
      was the compositor's first video frame ("not on worker thread"). It is made at start-up now (0003).
      Found by printing the stack at the failing assertion (`MozWalkTheStack`), since the kernel's report
      of a dying program gives one address.
    - *The film stopped for seconds and the decoder was made anew*: while the unit had no room for a
      picture the decoder took frames out of it and kept them until the picture was in. A frame is the
      unit's memory and comes back only after Firefox has shown it, so frames held by the decoder were
      room that could never come. A frame taken now goes to Firefox at once and the picture waits for the
      next call (`GiveTheWaiting`).
    - *The same with all frames out*: Firefox holds nine or ten frames all the time (its queue of three, and
      those its compositor lets go of only as newer ones arrive), so a limit of seven, then eleven, was a
      limit at the edge. The unit has eighteen frames now (kernel, `FRAMES_SPARE`) and thirteen may be out.
    - *It could not catch up once behind*: Firefox asks for one frame at a time, and a call's way to the
      decoder's process and back is about 10 ms here, the unit's part 9 more. The decoder asks the unit
      for the next frame after it has answered, so the next call is answered at once (`FetchAhead`).
  - **With software drawing** (`RIO_FIREFOX_GPU=0`) the compositor has no GL, and frames are copied as
    before; `RIO_FIREFOX_VIDEO_COPIES=1` is the same on the GPU path, as the control.
  - **The picture was wrong until the same evening, and the figures above did not show it.** Every frame was
    drawn into the top left quarter of the video's place, the rest smeared from its edges: the PowerVR driver
    answered half the size to `textureSize()` for an imported buffer, and WebRender divides by that
    (`patches/mesa`, 0011, `docs/gpu/mesa-on-rio.md`). All of the runs above counted frames and timed them, and
    none looked at one; the first screenshot did. **A change to how a picture gets to the screen is not
    checked until somebody has looked at the picture.** Pictures after the fix, 480p and 1080p, are whole.
    The same evening the kernel learned to begin a stream anew in the memory it had (kernel/CLAUDE.md, the
    video unit): a 1080p stream after a 720p one, or begun anew, was refused for want of one run of memory.
  - **Where the time goes on YouTube now** (2026-12-27, the LTT video, per thread from the kernel debugger's
    `threads`, and 36 samples of the page's main thread by `thread <tid>`): the decoder's process 4% of a
    processor, the audio decoder's 8 to 30%; **the page's content process 60 to 110%, its main thread the
    busiest thread on the board**, and the parent process near 100% of one for the first 40 s of a page.
    The machine as a whole is at about 150% of 400: it is one thread at a time that is full. Of the main
    thread's samples while busy, 16 were in the script engine (parser, bytecode emitter, baseline compiler,
    collector), 15 in the C library and one in compiled script. In the C library: the allocator (musl's,
    Firefox being built with `--disable-jemalloc`), the JIT's code flushes and protection changes, and
    128-bit float routines. The kernel's side of those calls is small (`/proc/syscalls`: 10 us a
    `riscv_flush_icache`, 32 us an `mprotect`, 21 us a `munmap`). When the script falls behind, YouTube's
    own code stops appending media in time: one run ended at 62 s with "waiting for data" on the audio
    track and the page's "Something went wrong". **Next: Firefox's own allocator in place of musl's, then
    the same samples again.**
  - **The script engine's baseline interpreter read its bytecode at odd addresses, and this processor
    cannot** (2026-12-27, `patches/0008-riscv64-values-at-any-address-are-read-a-byte-at-a-time.patch`).
    Matt's guess that YouTube's script was what starved the video led here. SpiderMonkey's RISC-V back end
    says `SupportsUnalignedAccesses() { return true; }`, and the baseline interpreter loads every 16-, 24- and
    32-bit operand of the bytecode with one load at `pc + 1`. The RISC-V specification lets a core trap a
    load that is not aligned; the JH7110's U74 does, and the firmware does the load in its place, about
    0.6 us each. Found with the engine's own shell on the board (`--enable-js-shell`): with only that tier
    a counting loop took 6.6 us an iteration, nine times the plain interpreter, all of it in generated
    code and three quarters of the samples on four instructions.
    - The back end now has `loadUnalignedBytes` (a value gathered a byte at a time) behind
      `load16Unaligned*`, `load32Unaligned` and `loadUnalignedValue` for an `Address`, and the baseline
      interpreter's operand loaders use those.
    - **Measured in the shell on the board:** that loop of a million, baseline interpreter only,
      6,600 ms -> 984 ms. 3,000 small functions each run 12 times, all tiers: 3,091 -> 2,258 ms; 40 times:
      4,057 -> 3,043; 150 times: 7,354 -> 6,034. The optimising tier was never affected (30 million
      iterations in 0.79 s before and after).
    - **Counted by the firmware** (`/proc/misaligned`, new in the kernel for this): a loop of 300,000 made
      2,888,454 emulated loads before and 3 after.
    - **On YouTube it is now a small cost, not the answer:** 1,000 to 28,000 emulated accesses a second
      while a video plays (under 2% of a processor) and one burst of 224,000 a second while the page
      loads (about 13% of one, for ten seconds). The page's process still takes 45 to 95% of a processor:
      what is left there is the script's own work, and the middle tiers on this back end are still no
      faster than the plain interpreter until a function has run some hundred times.
    - **The same answers from every tier** (`userland/ui/firefox/test/tiers_agree.js`: constants of every
      width, doubles, jumps, switches, many locals and arguments): one line, the same from the plain
      interpreter, the baseline interpreter, the baseline compiler and the optimising one, and the same
      as the engine before the patch.
    - Left: the same helpers for a `BaseIndex` (DataView and typed-array code still trap), the stores
      (700,000 emulated in a small string and JSON benchmark), and whatever else `/proc/misaligned` shows
      in the rest of Firefox.
  - **How many pictures reach the screen, and the wait that held them** (2026-12-27, evening). The
    compositor "discards" a video frame it never drew, and it discarded a third of them. The window client
    counts now (`RIO_WINDOW_FIGURES=1`: every 120 pictures shown, how many a second and how long each
    waited for the desktop's word): **18 to 19 pictures a second during a film, each waiting 26 to 35 ms**
    for EV_SHOWN, the answer added that morning against tearing. The display server sent it after it had
    composed the frame; what the program needs to know is only that the picture it showed before is read
    no more, which is so as soon as the show is taken (requests are taken between two compositions).
    displayd answers there now (`clients.c`, `show`): **9 to 10 ms a picture, 24 pictures a second.**
    Waiting before the next drawing instead of after the show was tried first and changed nothing (the
    browser's render thread has its next frame ready at once), and was taken out again.
    - Before that the display server itself had to be mended: it was copying every window each frame
      (`userland/ui/accel/README.md`, the last section); it holds 60 frames a second under the browser now
      and takes the browser's window as a GPU buffer.
    - What is left of a frame is the browser's own drawing, about 32 ms with its wait for the GPU, and half
      a tick of the display server, which takes requests at its ticks and could take them as they come.
  - **What holds a film at 17 to 21 pictures a second: the kernel's one lock** (2026-12-28,
    `refs/minikern/2026-12-28-the-kernel-lock-under-a-film-in-firefox.txt`). While Firefox plays the local
    1080p film the lock is held 64% of the time and found taken at 91% of 25,900 takes a second; threads
    wait 1.33 hart-seconds for it every second. Firefox makes 18,300 system calls a second (futex, ioctl,
    recvmsg, epoll, ppoll, sendmsg) from a dozen threads in five processes, and a picture's way from the
    decoder to the screen passes through most of them in turn. Sampled, the browser's main thread and its
    compositor thread are runnable and standing in a system call's return, not computing. No one call
    stands out: ioctl, the return to user, futex, thread resumes and the socket calls each hold it about a
    second in twenty. **Matt, watching the monitor during that run (2026-12-28): "perfect - not even
    stuttered for a second"**; the run before it, which he saw too, was the one sampled through the kernel
    debugger, which stops every hart at each sample. So 17 to 21 pictures a second of this film in the
    window's own count looks smooth to the eye; tearing he did not mention. **This is the limit, more than anything in the browser**: less under the lock (the
    return to user and the resume of a thread are a third of it), or more than one lock.
  - **A page is held by the same lock, entirely** (2026-12-28, the same file): while `https://www.onet.pl`
    loads from a fresh profile the kernel lock is held 60 of 60 seconds and waited for 108 hart-seconds;
    Firefox is charged two processors' worth of time, most of it spinning for the lock. Preloading another
    allocator (mimalloc) changes nothing two runs can show, so **the allocator, the HTML engine and the
    script engine are not where a page's time goes on this kernel**: the way back to user mode and the
    resuming of threads are two fifths of the lock's held time, then ioctl, futex, mmap and file calls.
    Tuning the browser's engines comes after the kernel lets more than one thread in.
  - **Still open.** A local film (`file://`, 1080p) falls behind in two stretches of every run, around 20 to
    40 s and 110 to 120 s after the start, with the copy as without: the decoder stands idle there and
    Firefox takes 300 to 500 ms to bring it each picture, so it is how Firefox reads a local file through
    its parent process, not the video path (in between: 302 frames in every ten seconds). YouTube, whose
    data is in memory, does not show it. The compositor still reports about every second frame "discarded"
    while 30 arrive: its own frame rate is the next thing to measure. Nobody has judged the picture by eye.
    **Narrowed, 2026-12-27** (`MOZ_LOG=MediaFormatReader:5`, two runs of two minutes): a stall is **one decode
    round trip that takes seconds**. The reader hands the decoder one picture and waits for its answer; in the
    run that logged the round trips, the answer for the picture at 112.43 s of the film came 7.06 s later and
    the next one's 3.34 s later, where every other round trip of the run but two took under 0.3 s (the run
    before it, without those lines, stopped showing frames for 3.5 s at about the same place, near 110.9 s of
    the film). Not the picture's size (the film's large key frames are elsewhere, `ffprobe`). Probably not
    inside the decoder's own `Decode` either: its summaries across the first run's stalls have 13 to 16 ms a
    frame asking the unit, no call with every frame out and the unit never "not ready", though no summary
    was printed inside the second run's stall itself. So the seconds pass between the two processes (the picture on its way to the decoder's
    process, or the frame on its way back), or before the decoder's task runs. Everything after is the
    player's own catching up (frames discarded as late, a skip to the next key frame).
    **With times at every end of the round trip** (a build with log lines in `RemoteDecoderChild::Decode`,
    `RemoteDecoderParent::RecvDecode` and their answers; not kept): in a stall **every leg is slow at once**,
    in both processes (the picture's way over 0.2 to 1.6 s, the decoder's own call up to 1.2 s, the reply's
    way back up to 4.8 s), so no one step is the cause: both processes stand still together. And **the stalls
    follow the clock since the browser started, not the film**: the short 480p test film stalls 20 to 40 s
    after the start as the 1080p one does, which then stalls again at 110 to 130 s. What it is not, each
    measured: the processors (50 to 110% of 400 in use), files waiting to be written (`Dirty` stays under
    5 MB), the size of the log (6 MB or 19 MB a run, the same stalls), Firefox's spare process
    (`dom.ipc.processPrelaunch.enabled` off, the same). **Every one of these runs logs to a file on the root
    volume, and the lines that time a leg are writes to it**: a run with no `MOZ_LOG` at all shows 15 to 23
    pictures a second in the window's own figures with dips but no way to tell a three-second stall from
    them, so whether the stall exists without the logging is **not known**. The kernel's lock-hold timing
    read zero when switched on at run time (`echo 1 > /proc/klocksites`: counts, no times), so it was no
    help.
    **With a measure that writes no file** (2026-12-28: `node_frames_given` in `/proc/vpu`, read once a
    second), on a board just booted: three runs of 130 s, the unit gave out 30 frames a second throughout in
    two of them (one with the full log to a file, one with none), and in the third, with no log, stood for
    five seconds once, about a minute in. So **the log is not the cause** (a stall happens without it and a
    logged run can be clean), and **the regular stalls of the evening before were the board's state after
    hours of tests** (its load stood near 4 with nothing running), not something every run has. What is left
    is an occasional stall of seconds: **in six runs of 130 s after a boot, two had one, of five seconds, both
    54 to 58 s after the first frame** (one of those two had a second of two seconds at 84 s); the other four
    gave 30 frames a second throughout. The same second in both says a cause that keeps time, by the film or
    by the browser's start; which is not settled. **A boot with `minikern.klocksites`**, three more runs:
    two clean, one with a stall of eight seconds 85 s in. `/proc/klocklong` stayed empty and the hold times
    of `/proc/klocksites` and `/proc/klockphases` read 0 beside their counts, at run time and from the boot:
    **the lock's timing was not working on that kernel** and said nothing either way: the cycle counter had
    been stopped on every hart since the day before, by the code that counts unaligned accesses
    (`kernel/CLAUDE.md`, "Stopping every counter"; repaired 2026-12-28). That also means the kernel no
    longer let other harts in during a long hold, so **every figure above from 2026-12-27 on was taken on a
    kernel that held its lock longer than it should**. **Measured again on the repaired kernel:** four runs
    of 130 s, 30 frames a second throughout, the worst a dip of two seconds in one run and of one second in
    another (both 82 to 83 s in), no stall of five seconds or more, where three runs of nine had one before.
    Four runs are few. **The dip is probably the film's**: the counter's seconds 82 to 83 are about 75 to
    85 s of the film, and that is its heaviest stretch in the first two minutes (600 kB of video a second
    from 79 to 84 s, `ffprobe`, where the seconds around it have 60 to 300), so a picture there costs the
    unit more than the round trip leaves it. The kernel's own player shows every frame of that stretch on
    time, so it is the browser's one-picture-at-a-time round trip that has no room, not the unit. Not
    proven: the unit's time for a picture was not read during a dip. `/proc/sleeps` does work: over that boot no timed sleep woke more than 0.21 s late
    and none waited more than 0.11 s for a processor after it, so **the kernel did not stand still for
    seconds**: the stall is the browser's processes waiting, on each other or on something they asked for.
    In nine runs after a boot, three had one stall (at 54, 54 and 85 s): not the same second after all.
    **Next:** the player's state changes and the reader's requests around a stall, with the kernel's
    counter as the clock, on a board just booted.
- **H.264 on the board's video unit, inside Firefox** (2026-12-27, `patches/0006-h264-on-the-boards-video-unit.patch`;
  Matt: "We have all the ingredients. Please cook this one").
  - *What it is.* A decoder module of RIO's (`dom/media/platforms/rio/RioVideoUnitDecoderModule`), first in the
    decoder process's list when Firefox runs as RIO's and `/dev/video-decoder` is there
    (`RIO_FIREFOX_NO_VIDEO_UNIT=1` leaves it out). It takes H.264 up to 1920x1088 as Annex B (Firefox converts),
    writes a picture a call, keeps six pictures ahead inside the unit before it asks for frames (asked with
    less, the unit waits 40 ms for more stream each time), reads each frame through the device's mapping
    (`VPU_IOC_FRAME_AT`, kernel of the same day), hands it to Firefox as an ordinary planar picture and gives
    it back at once. The decoder process's sandbox is told of the device; its `ioctl` filter already lets the
    type `'V'` through.
  - *One holder.* The device has one, and a page keeps a second decoder ready (YouTube's adverts). A decoder not
    given a picture for a second gives the unit up to one that asks, and tells Firefox to make it anew if it
    is used again (`NS_ERROR_DOM_MEDIA_NEED_NEW_DECODER`): the unit's if free then, FFmpeg's if not.
  - *Measured.* An LTT video on YouTube: 283 to 299 frames shown in every ten seconds for a minute, no skip, no
    restart, 7 ms a frame in the decoder (it was 87% of a processor in software, and the stream fell to
    144p). The local 1080p film: its clock in real time and 30 frames a second for stretches, where software
    showed two; but a 1080p frame costs 26 ms (8.5 in the unit, 17.5 making Firefox's picture, of which 7 is
    the read and the rest Firefox's own shared buffer for each frame), which is a 30-frame budget with
    nothing to spare: at a start it is over, the player calls the video late, skips to a key frame and the
    stream begins anew (some eight times in two minutes).
  - *What is next.* Frames handed on as GPU buffers with no copy (Firefox has `DMABufSurfaceYUV` for this, the
    kernel `VPU_IOC_FRAME_GPU`): it takes away the 17 ms and the compositor's upload of every frame; the
    compositor is the busiest part now (126% of a processor, a third of the frames discarded there).
  - *A mistake to avoid:* a playlist's address with no video id plays YouTube's one-minute placeholder, not
    the playlist. The LTT figures of the entry below are that placeholder's; the ones here are a real video's.
- **A real video on YouTube: the decoder is what cannot keep up** (2026-12-27; Matt: an LTT video "looks like
  5 FPS with tearing"). Two minutes of an LTT playlist's video on the kept profile, drawn on the GPU:
  - Firefox's decoder process takes **87% of a processor for 480p H.264** (page 67%, browser 45%, desktop 5%;
    2.1 of 4 processors in all). FFmpeg in software on these cores is good for about 480p30 and nothing above:
    at the 720p or 1080p a normal window starts with, frames come late ("video starts being late" 131 to 203
    times in two minutes, some 740 frames "discarded by compositor"), playback stops to buffer, and YouTube
    lowers the stream to 240p and 144p by itself. Not the drawing, and not the processors together: one thread.
  - **The cure is the board's video unit inside Firefox** (1080p at 97 frames a second; VLC uses it). Not built.
  - *Tearing* was a second fault, the desktop's and the window client's. Since the desktop takes a GPU-drawn
    window's pictures where they lie, nothing kept a program from drawing its next frame into the picture the
    desktop was still reading. The desktop now says when it has composed a shown picture (`EV_SHOWN`, after
    each frame), and `rio_window_show` returns only then (a tenth of a second at most): the program is paced to
    the desktop's sixty frames and never draws under a read. Benchmarks that count frames ask not to wait
    (`rio_shows_at_once`). **Not yet looked at by eye on the monitor.**
  - `layout.frame_rate` is 60 again in `rio.js` (it was 30 from the days of software drawing). By itself it
    changed little here: the frames are lost before the compositor.
- **YouTube sends H.264 since 2026-12-27** (Matt, 2026-12-26: "We need to force YT to serve MP4").
  - *This build plays every kind but AV1.* `userland/ui/firefox/test/media_support.html` asks Media Source,
    the video element and `mediaCapabilities`: yes to H.264 baseline, main and high, H.265, AAC, VP9 and
    Opus, no to AV1 (switched off in `rio.js`). The note below that Media Source refused most `avc1`
    profiles no longer holds.
  - *Why YouTube sent VP9 all the same.* `media.mediasource.vp9.enabled` is the preference that takes VP9
    out of Media Source, and Firefox ignores it while it believes there is no hardware video decoding
    (`IsVP9Forced` in `dom/media/mediasource/MediaSource.cpp`); `media.hardware-video-decoding.force-enabled`
    does not change that belief in a headless build. `patches/0005-media-source-vp9-preference-decides.patch`
    lets the preference decide when Firefox runs as RIO's (`MOZ_RIO`), and `rio.js` sets it to false.
  - *Result.* The test clip arrives as `video/avc` (two runs of two with no test preferences) and plays in
    real time. It is not cheaper as a whole (1.5 processors while playing, as with VP9); the decoder's
    process takes 18% of a processor against 25%. The reason to want it is the video unit, which decodes
    H.264 and not VP9: **that is the next step, and nothing of it is built in Firefox yet.**
  - A first sample said "half the processor time": it fell in a quiet ten seconds. Two more runs corrected it.
- **Drawing on the GPU is the default since 2026-12-27** (`rio-firefox`; `RIO_FIREFOX_GPU=0` is software
  drawing as it was). What stood in the way, and what was checked the same day:
  - *A browser killed in the middle of GPU work*: three times `kill -9` of every process 45 s into the
    YouTube page; each time gears drew at 173 FPS straight after, no job took over 5 ms, and the GPU was
    not started anew. And a restart, should one come, no longer takes the machine down (`kernel/CLAUDE.md`,
    "A register of a device whose power is off").
  - *Pop-ups were drawn sheared*, a pixel a row. The GPU writes a picture's rows in units of two pixels, so a
    picture of an odd width has rows one pixel longer than its width, and the window client gave the width as
    the row length to the desktop and to the GL import. `rio_picture_row()` (`rio_window.h`) is the row length
    of a GPU-drawn picture: its layout in the surface, what the desktop is told, and the pitch every importer
    gives (Firefox's `RenderCompositorRio`, `tests/gpu/gl/glwindow.h`, rio-vlc). The main menu is right now.
  - *A second window* (New Window) and *a change of size* (the title bar's button, 1280x744 to 1280x720)
    draw as they should. Not tried: dragging an edge to an odd width, a pop-up of a pop-up.
  - The first start on a new profile still compiles shaders for about a minute.
- **YouTube plays in real time, with the normal sound output, drawn either way** (2026-12-27; the test of the
  2026-12-26 entry below, which took 59 s for a 19 s clip and gave up). Same clip, same harness.
  | Drawing | Runs that played | The clip's 18.9 s took | Processors while playing |
  |---|---|---|---|
  | Software | 3 of 3 | 18.9 s (1.00x, no second without progress) | 2.8 (parent 1.9, page 0.7, decoder 0.2) |
  | GPU, before the fix below | 0 of 6 within 80 s on a kept profile | - | one, spinning |
  | GPU, with the fix | 6 of 6, and a seventh for the picture | 18.3 to 20.1 s (0.94x to 1.00x) | 1.7 (parent 0.65, page 0.63, decoder 0.25, displayd 0.13, soundd 0.08) |
  `refs/ui/2026-12-27-firefox-youtube-on-the-gpu.png`. Three things were in the way, in the order found:
  - **The sound's clock** was cured by the libpulse change made for VLC (`pa_stream_get_timing_info` current
    at every ask): nothing else changed between yesterday's 59 s and today's 18.9 s with software drawing.
  - **The page's main thread spun in SpiderMonkey's riscv64 assembler** (`Assembler::jumpChainTargetAt` under
    `branchOffsetHelper`, found with the kernel debugger's `thread <tid>`), on the GPU path nearly every time
    and with software drawing not once in three (the page runs other code when it has WebGL). It is the walk
    the 2026-12-26 entry took for a cycle and thought fixed by 153. **It is not a cycle, it is quadratic.**
    An unbound label's uses are a chain from its first use to its last, and a cache keeps the last. When the
    kept one could not reach a new use (a short branch reaches 4 KiB), 153 walked the chain from the label's
    *first* use to find the end, linked the new use there, and **did not update the cache**: so every later
    use of that label walked the whole chain again. A function with tens of thousands of branches to one
    label took minutes. `patches/0004-riscv64-label-uses-appended-from-the-last.patch`: the end is looked for
    from the kept use (it is the end, or its veneer is), the new use is remembered, a kept use that already
    leads to its veneer is not written over (153 could drop a veneer out of the chain that way, and a short
    branch needs it when the label is bound), a walk longer than the buffer has instructions fails the
    compilation instead of going on, and so does an end that cannot reach the new use (153 left that use out
    of the chain without a word). Upstream has since rewritten all of this (no label cache, labels chained
    from the latest use): **the patch is for 153 and goes when a release with the rewrite is taken.** A page
    process's stderr goes nowhere, so a message from the assembler was never seen: the debugger was the
    instrument.
  - **A run that looks slow may be the clip played twice**: YouTube starts it again, and the last clock
    reading is then of the second pass. Read the player's states (`COMPLETED`, `SEEKING`) with the clock.
  - On a new profile the GPU path still spends its first minute compiling shaders: measure on a kept one.
- **Firefox on the GPU died one start in three, and it was the kernel** (2026-12-27). The line "Failed to
  create EGLConfig for WebRender" of the entry below is not the cause: it is printed by every start, Firefox
  asking first for desktop GL and then for OpenGL ES, which it gets. The starts that died did so in a fault:
  the JavaScript parser reading a script's text (`js::unicode::CountUTF16CodeUnits`, called from
  `TokenStreamAnyChars::computeColumnOffsetForUTF8`) in memory that had become a new thread's stack
  reservation, or a `memcpy` storing past the end of a mapping.
  - **The cause.** When a mapping of a file was unmapped, the kernel let the file go in the middle of removing
    the region's record, and letting go can sleep (a shared file written out, a GPU buffer given back).
    Another thread mapped or unmapped meanwhile, and the removal went on at a stale place: the record of some
    other, live mapping vanished. The next `mmap` was then put over that mapping. Firefox unmaps shared files
    and GPU buffers all the time from many threads, and the 2 MiB stacks of the GPU patch made the stolen
    ranges large. Fixed in the kernel (`kernel/CLAUDE.md`, "A hook called in the middle of a loop").
  - **How it was found.** The kernel now keeps the last address-space calls of every program and prints, when
    one dies of a fault, those near the faulting address: the record showed one thread's `mmap` answered with a
    range that held another thread's live buffer.
  - **Proof.** `tests/userland/mapguard` loses buffers' bytes on the kernel before and passes five times of
    five after; Firefox on the GPU started ten times of ten (it was dying by the second or third start).
  - **What it may also have been.** Any crash of a many-threaded program that unmaps shared files: the
    unexplained Firefox deaths of the earlier entries were not looked at again.
  - A test browser's profile gets `toolkit.startup.max_resumed_crashes` -1 in its `user.js`: a start counted as
    a crash otherwise shows a dialog instead of the browser, and looks like a start that worked.
- **Back to the bring-up on 2026-12-27, after the display stack and VLC** (Matt: "After this one go back to
  firefox bringup"). What changed underneath since the entries below: the desktop composes on the GPU by default
  and takes a GPU-drawn window's memory with no copy; Mesa has nine patches (gears through zink 33 -> 173 FPS);
  RIO's libpulse answers `pa_stream_get_timing_info` currently (it answered from a periodic refresh, and VLC's
  clock fell behind without end: **the same symptom as the entry below**, where Firefox's media clock "follows
  the audio device, which does not take audio at real time"); the video unit's frames can be had as GPU buffers
  (`VPU_IOC_FRAME_GPU`, `tests/gpu/gl/vpugl.h`, as VLC's module uses them).
  **First result:** with `RIO_FIREFOX_GPU=1` on the test profile, the local 1080p30 H.264 film with MP3 sound
  (`file:///root/video-test/bbb_sunflower_1080p_30fps_normal.mp4`) plays in the window with its sound's clock
  running: the scene 50 s into the film was on the screen 50 s after the address was entered. The processors
  are 87% busy doing it (FFmpeg decodes on them; VLC with the unit: 32%).
  **Not yet done again** (done the same day, the first entry above): the YouTube clip of the entry below, timed (that is the test that failed); the
  figure is one look at one scene, not a measurement.
  **Seen once, not reproduced** (explained the same day, the entry above): at the first start after a boot, "Failed to create EGLConfig for WebRender"
  and the browser gone; the next clean start drew on the GPU. Starts killed with `kill -9` (my own, comparing
  drivers) leave the profile asking about Safe Mode and session restore: end a test browser with a plain `kill`.
  **What it points to next:** H.264 through the video unit for Firefox as for VLC; YouTube timed again, and
  its MP4 question; drawing on the GPU as the default once a killed browser can no longer leave the GPU hung.
- **YouTube stalls because of the audio output, with either way of drawing** (2026-12-26, profiled:
  `docs/ui/youtube-playback-profile-2026-12-26.html`). With the normal audio output a 19 s clip took 59 s and
  gave up (the media clock follows the audio device, which does not take audio at real time, and stands still
  for seconds); with a null audio device (`media.cubeb.force_null_context`) the same clip plays at 0.99x real
  time, every frame presented. The network is not it (the clip is one request of 551 KB in 0.44 s), nor
  decoding (12 ms of CPU a 320x240 frame), nor the kernel's table of TCP connections (27 of them at most).
  Software drawing manages about 5 frames a second during video. Open: where in the audio path (Firefox's
  audio thread, RIO's libpulse, soundd) the time goes. **A film that stays at 0:00 is no test of drawing**: look
  at the time under the picture before measuring anything.
- **The white square in the middle of YouTube's player is its buffering spinner**, which software drawing fills
  in as a rectangle; the GPU path draws the arc.
- **H.264 from YouTube** (overtaken on 2026-12-27, the entry above): this build answers "not supported" to Media Source for most `avc1` profiles (it says
  OK for the baseline one), so switching VP9 off (`media.mediasource.vp9.enabled`; the
  `media.mediasource.webm.enabled` of older notes no longer exists) does not yet make YouTube send MP4.
- **Pings from a laptop on Wi-Fi are no measure of the board**: during a film it lost 100% of them while the
  wired workstation lost none in the same seconds.

### Where the time goes on a page with nothing in it (2027-01-01)

Matt's note on plan E4.16 (2026-12-31): Firefox "would have trouble opening quickly even simple webpage with couple
GIFs, PNGs and very basic CSS... validate what we can do with Firefox itself." Measured on the board, Firefox
153.9.0esr as installed, a warmed profile, every figure from three runs after a first that is thrown away.

*The page:* 1 KiB of HTML with a style sheet, two PNGs, an animated GIF and a table, read from the disk
(`file://`): no network, no script of its own. *The harness:* a second page that loads the first in a frame ten
times, one after another, times each from the request to two animation frames after its load event, prints the
figures on Firefox's standard output (`devtools.console.stdout.content`) and closes the window
(`dom.allow_scripts_to_close_windows`), which ends Firefox. The launch and the exit are timed from outside.

| | launch to the first navigation | the ten loads, each (median) | exit | CPU: Firefox's own / the kernel's |
|---|---|---|---|---|
| Firefox's own headless mode, no window, no GPU | 7.7 s | 0.33 to 0.45 s | 4.3 s | 25 s / 30 s |
| RIO's window, software drawing (with the fewer-processes and quiet-start preferences below; 9.9 s in the one run without them) | 8.5 s | 0.62 to 0.86 s | 3.6 s | 26 s / 32 s |
| **RIO's window, GPU drawing** (as installed that night; 11.7 s since the kernel has `flock`, below) | **13.3 s** | 0.41 to 0.55 s | 6.6 s | 38 s / 47 s |
| the same, a new profile's first start | 18 s | | | |

**So the page is not what is slow: a simple page takes half a second once Firefox runs. Starting Firefox is:**
13 s before it begins to load anything, and another 2 s for the first page, with the GPU; 8.5 to 10 s with
software drawing. What that start is made of, as far as it was measured:

- *Firefox's own front end.* 22 s after a launch the parent's main thread has used 16 to 19 s of processor: it is
  busy nearly all the time, in Firefox's own start-up (its interface is script). Its DOM workers used 5 to 9 s
  more, IndexedDB's threads 2.5 s, the extensions' process 1.3 to 3.3 s. None of that is the page.
- *The GPU path: 4.3 s of the start, 3 s of the exit* (12.8 s against 8.5 s, the same preferences both ways). A
  bare GL program has its context in 0.6 s (`glinfo`), so most of it is WebRender starting on this driver. Not found which part (its shaders through Zink and the PowerVR
  compiler are the likely one: not measured). `gfx.webrender.program-binary-disk` changes nothing (13.1 s), nor
  does `mesa_glthread=false` (13.1 s).
  **Mesa's shader cache kept nothing, because the kernel had no `flock`** (found and fixed 2027-01-01). Mesa
  locks each cache entry's temporary file before it writes it and gives the entry up when the lock fails; the
  call answered "not implemented", so the cache folder filled with empty `.tmp` files and every start compiled
  every shader again. (`MESA_GLSL=cache_info` is what showed it: "putting program metadata in cache" at every
  run and never "loading ... from cache". `MESA_SHADER_CACHE_SHOW_STATS` was a false trail: its "hits = 0,
  misses = 0" came from short-lived helper processes, and Firefox's own GL side never prints it.) With `flock`
  in the kernel (`kernel/flock.c`, `tests/userland/flock`) a second run of `rio-gears` loads its program from
  the cache, and **Firefox's launch to navigation is 11.7 s where it was 13.3 s** (four runs: 11.7, 11.6, 11.8,
  11.7; the whole run 27.6 s where it was 29.5). The cache grows by only some 100 KiB: it keeps the GL front
  end's work, and Zink's pipelines are still built by the PowerVR compiler at each start, which is what is left
  of the GPU path's cost.
- *The kernel.* In every run the kernel's processor time is larger than Firefox's own. One GPU run (31.7 s):
  the kernel lock taken 1.2 million times, 73% of them after a wait; held 14.2 s, **waited for 20.6 s**, beside
  37.6 s of Firefox's own. Who held it: page faults 3.1 s (272,000 of them), traps with no tag 2.5 s, the timer
  1.6 s (145,000 interrupts), `mmap` and `munmap` 1.4 s, `read` 0.85 s, `openat` 0.59 s (152 us each). With a
  lock for each address space (plan K4.3 step 4b, `minikern.spacelock`) the launch is 13.0 s where it is 13.8 s
  in the same session without: 6%.
- *Firefox's processes and its start-up services: next to nothing.* One content process and no prelaunch
  (`dom.ipc.processCount` 1, `fission.autostart` false, ...): 12.7 s, and each load slower (0.64 to 0.85 s).
  Thirty preferences that switch off what a start asks the network and the profile for (updates, safe browsing,
  the new-tab page, remote settings' polling, Normandy, ...): 13.3 s, no change. Both together: 12.8 s.

**What can be done, by what it would give:**

| What | Gives | Costs |
|---|---|---|
| Keep Firefox running: started with the desktop, or left running when its last window closes, its window shown when asked | the 13 s, all of it: a window and a simple page in under a second | some 300 MiB held all the time; a decision about what "closed" means |
| Mesa's shader cache made to work (done: the kernel's `flock`) | 1.6 s of the start | done |
| Zink's pipelines kept from one start to the next (the PowerVR driver's pipeline cache gives back nothing to keep) | up to 2.5 s more of the start | work in Mesa's PowerVR driver |
| Start with software drawing | 4.3 s of the start | scrolling and film on the processor again: a step back |
| The kernel's lock taken apart further (K4.3 and on) | not known: the lock is waited for 20 s in a 30 s run, but step 4b alone gave 6% | weeks; it is every program's gain, not Firefox's only |
| Preferences | under a second | nothing |

None of these makes Firefox's own start-up work smaller: 16 s of one processor in its main thread is what this
version does before it shows a page, on a core of this speed. That part is Firefox's, and short of another
browser or a much lighter profile of this one it stays.

The page, the harness and the script are in `userland/ui/firefox/test/board/`.

### A film, counted (2027-01-01)

Plan E4.28 asks for a film in Firefox "decoded by the video unit", playing "at its own rate", "measured the way
VLC's is". The check (`test/board/page/film.html`, `film_timing.sh`): the 1080p30 Big Buck Bunny from the disk in a
`<video>` that fills the window, and each second for a minute the film's clock and
`getVideoPlaybackQuality()`; the video unit's own count (`node_frames_given`) before and after.

**Read this first: the check must let the browser settle, and the first version did not.** Counted from the
moment the film began, a run dropped anything from 6% to 30% of its frames, and the spread between two runs of
one configuration was as large as any difference between configurations. Three conclusions were drawn from such
runs that night, written into this file and the kernel's notes, and were wrong (below). With 45 s of playing
let pass before the minute is counted (`film_timing.sh 1 45`) and a profile that is not new, runs agree to
within a frame or two a second.

| Settled, a warm profile, a minute | Dropped | Shown a second, of 30 |
|---|---|---|
| the kernel as installed (the timer tick without the kernel lock) | 4%, 4% | 28.8, 28.7 |
| the tick under the kernel lock, as before (`minikern.tickheld`) | 5%, 4% | 28.4, 28.7 |
| a pre-emption without the kernel lock too (`minikern.freepreempt`) | 4%, 4%, 4% | 28.7, 28.8, 28.8 |
| any of them, the first run after a boot or with a new profile | 26 to 33% | 20 to 22 |

| | |
|---|---|
| Decoded by the video unit | yes: about 30 frames a second handed out for as long as it plays |
| The film's clock against the wall's | 59.3 s in 59.3 s: it plays at its own rate |
| Frames late | about 70 of 1,780 in a settled minute; in the first 45 s after Firefox starts, one in four |
| The processors over a settled run (105 s) | Firefox's own about 84 s, the kernel's about 260 s, idle about 150 s |

So: the unit decodes it, it keeps its clock, and once the browser has finished starting about one frame in
twenty-five is late. **What drops frames by the quarter is Firefox's own first minute** (its privileged content
process with the new-tab page used half a processor during the film, its DOM worker, IndexedDB and telemetry
dispatcher more: 22 threads' times are in the night's notes), not the decoder and not a kernel option.

**Three things said here earlier the same night that the settled check does not bear out:**
- "the timer tick without the kernel lock moves it (25 to 27 frames where 23 were)": no difference once settled.
  That change stays the default for another reason, which was measured six times and held: an ordinary sleeper
  under a browser wakes within 15 ms where it took 41 (`docs/kernel/locking.md`).
- "a pre-emption without the kernel lock makes it worse (20 and 24% against 7 and 8)": no difference either way.
- "the kernel's lock stands in the way of a quarter of the frames": it is held and waited for as measured
  (47 s and 90 s in a 90 s run from a cold start), but the quarter was the start, not the steady film.

What was measured from a cold start and is still true as a description of that first minute: the kernel lock
taken 3.8 million times in 90 s, 87% of them after a wait; per frame some 85 GPU requests (27
`SYNCOBJ_TRANSFER`, 20 `SYNCOBJ_CREATE`, 20 `SYNCOBJ_DESTROY`: Mesa's Vulkan runtime making and throwing away
temporary fences around three submissions), 75 `fcntl` and 55 `close`.

Not measured: the sound beside the picture, and whether the page still answers while it plays.

### The start is the kernel's, not the browser's (2027-01-01, later the same day)

The section above ends "that part is Firefox's, and ... it stays". **That was wrong**, and Matt did not accept
it. The same binary with the same profile, headless, on the same board under Linux reaches its first
navigation in 2.5 s where it took 7.6 s here, and Linux's kernel spends 3.3 s of processor time on the run
where this kernel spent 32 s. The C library and the allocator are not it (measured). What is: every service
of this kernel costs several times Linux's, file services 20 to 35 times, and the one kernel lock is waited
for 7 to 12 s in a 20 s start. The evidence, the first three fixes (7.6 to 6.8 s headless, 11.35 to 10.1 s in
RIO's window on the GPU) and the list of what is left are in `docs/kernel/cost-of-services.md`.

In the main process's own time during a start, by a sampling profile: 29% in Firefox's library (flat: no
function over 1%), 46% in the C library (most of it the kernel's time, charged to the instruction after each
call; the allocator 14%, copying 4%), 11% in generated code.

## 5. Checklist for a new Firefox release

**How 151.0.3 became 153.9.0esr (2026-12-26), as a worked example.** The recipe takes a release beside the
installed one (`RIO_FIREFOX_VERSION` and its companions; each release has its own `.cache/ports/firefox-<version>`),
so nothing is lost while the new one is unproven. What differed: Alpine's patches come from `aports` master,
package `firefox-esr` (the `bmo-*` and `riscv64-no-lto` ones are gone, `rustix-statx` and `time64` are new);
the crates to unpin grew (`alsa`, `rustix`, `wgpu-hal`, `zeitstempel`); cbindgen had to be 0.29.4 (each
version now lives in its own directory under `.cache/ports/firefox/host`); the sysroot's NSS (3.123) was older
than 153 wants (3.125), so NSS and NSPR are built from Firefox's own copies (`RIO_FIREFOX_OWN`), which puts
`libnss3.so` and its companions beside `libxul.so`; and one hunk of the widget's patch needed a hand
(`GetNativeClipboardData` has a third argument). One 85-minute build, then the test of section 4.


1. In `userland/ui/firefox/build_firefox.sh` set `version`, and `alpine`/`aports` to the Alpine release that
   ships that version (its patches are for it). Read its `community/firefox/APKBUILD` for patches added or
   dropped, and bring `alpine_patches` in line; leave `fix-rust-target` out.
2. Set `cbindgen` to the version the new source names (`taskcluster/kinds/fetch/toolchains.yml`), and check
   the Rust version it asks for (`python/mozboot/mozboot/util.py`, `MINIMUM_RUST_VERSION`).
3. Run the recipe (a new version gets a directory of its own; remove the old one's when it is no longer wanted). A failure in
   `configure` or early in the build is most likely one of stage 1's rows again, in a new place.
4. `patches/0004-...` (the riscv64 assembler's label chain) is for 153's code: a release with upstream's
   rewrite (no `label_cache_` in `js/src/jit/riscv64/Assembler-riscv64.h`) does not need it, and it will not
   apply there: remove it then, and run the YouTube test of section 4 on the GPU path six times.
   If `patches/0001-...` does not apply: the files it changes are `widget/headless/Headless{Widget,
   CompositorWidget}.{h,cpp}` and `moz.build`. Apply by hand against section 4's table (what each hook does),
   then make the patch again with `diff -u` of the two trees. While trying a change to the widget by hand,
   `build_firefox.sh rebuild` builds the tree as it stands (the `build` step refuses a tree its patch neither
   applies to nor comes off: `patch -N` once put a hunk on twice). The tabs' script names Firefox's own
   things (`gBrowser`, `#TabsToolbar`, the `Tab*` events, `browser-delayed-startup-finished`): check each
   still exists.
5. Install as section 4 says, `rio.js`, `rio.cfg` and `defaults/pref/autoconfig.js` included (a new release adds telemetry of its own: watch
   `/proc/syscalls` for writes after the start, row 16). Run stage 0's three pages headless first (`--screenshot`, no `MOZ_RIO`): they
   separate a kernel or library problem from one of the window's. Then with `MOZ_RIO=1`.
6. When something fails on the board, section 2's instruments say where: the kernel's fatal-fault report,
   `/proc/callerrors`, `MOZ_LOG`.
