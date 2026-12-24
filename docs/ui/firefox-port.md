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
| 1. Our build | Firefox built from source for riscv64 musl by a recipe of ours | started (2026-12-24) |
| 2. Native windows | Firefox's headless backend given RIO windows: frames and input through displayd's protocol, no GTK or Wayland call | designed |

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
| 12 | `Failed to launch tab subprocess @FSC::SFNS::Send` | the fork server's route does not work yet (its socket is closed when the parent sends) | open; `dom.ipc.forkserver.enable` false meanwhile: children are started directly, and work |
| 13 | a child ends with SIGILL once seven processes run (`illegal instruction at sepc ...`, the reported instruction a valid one) | not known: a Rust abort, or a hart running stale code | **open: next** |
| 14 | each process reads all of `libxul.so` (140 MB) for itself; a start takes a minute | kernel: a private file mapping is a copy of the whole file for each open, with no cache shared between processes | open; the largest cost in time and memory |
| 10 | `/proc/<pid>/maps` cut at 4 KiB and without file names | `PROCFS_MAX_BYTES`; regions do not record a path | open; Firefox's own crash reporter and profiler read it |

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

**The settings the probe runs with** (`/opt/alpine/firefox/browser/defaults/preferences/rio.js`):

```js
pref("javascript.options.content_process_write_protect_code", true);  // row 6a: stays, a build of ours has it
pref("dom.ipc.forkserver.enable", false);                              // row 12: until the fork server works
pref("network.http.http3.enable", false);                              // row 11: until QUIC is looked at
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

**Where it is.** RIO's side is written and proven on the board by itself: `userland/ui/firefox/src/rio_window.{c,h}`
is the window client, and `test/rio_window_demo.c` drives it as Firefox's compositor will (a window drawn
between lock and unlock; a click, keys, maximize and the close box all arrive). Firefox's side is
`patches/0001-headless-widget-rio-windows.patch` (changes to `widget/headless` only), written against the
interfaces read in the source; it has not been compiled yet (stage 1's build is running).

**To run it:** `MOZ_RIO=1 firefox --headless`, with the window areas' policy naming Firefox's path
(`/etc/rio/areas.d/30-windows.conf`). A policy line that names a program not on the disk is refused whole,
so the path is added when Firefox is installed, not before.

**Known to be missing in this first cut:** Firefox's pop-up widgets (menus, panels, tooltips) are widgets
of their own and get no window yet; the desktop's dark look is not passed on; keys go as plain key events
(no input method).

## 5. Checklist for a new Firefox release

*(written as the stages are finished: each step that had to be done by hand becomes a line here)*
