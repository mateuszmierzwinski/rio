# fssd — QuokkaOS file storage server

`$MONOREPO/CLAUDE.md` applies in full (read it and `$MONOREPO/ORG.md` first); this file records
what is specific to fssd. Gazelle is never run; BUILD files are hand-written, one per package, each
starting with `package(default_visibility = ["//userland/quokkaos/fssd:__subpackages__"])`.

fssd runs on the **minikern** kernel (`kernel`, a from-scratch RISC-V
kernel implementing Linux's syscall ABI) as a QuokkaOS service on a VisionFive 2 board: a 4-core
1.5 GHz U74, 4–8 GB RAM, slow storage (SD 16 MB/s, NVMe ~300 MB/s). It must also build and run on a
Linux PC (`:fssd`), where the host tests run. The board build is `:fssd_riscv64` (`goos = linux`,
`goarch = riscv64`, `pure = "on"`, `static = "on"`, `-s -w`), the same shape as
`//userland/quokkaos/cmd/statsd:statsd_riscv64`.

## What it does

The admin sets up a login and password on first visit to the web panel, then sees the board's
drives (everything `/proc/volumes` lists except boot partitions), mounts and unmounts them, creates
**shares** (a directory on a drive), creates **users**, gives each user read or read-write on each
share, and turns each **protocol** on or off per share and globally:

| Protocol | Package | Default port | Auth |
|---|---|---|---|
| HTTP (panel + file browser + downloads with Range + resumable chunked uploads + video playback) | `internal/api` (Gin) | 8070 | panel session cookie |
| FTP (RFC 959, 2389, 3659; passive) | `internal/proto/ftp` | 21, passive 50000–50099 | USER/PASS |
| TFTP (RFC 1350, 2347–2349, 7440; read-only, for network boot) | `internal/proto/tftp` | 69/udp | none: serves the one boot share, read-only |
| S3 (MinIO-compatible subset, Signature V4) | `internal/proto/s3` | 9000 | per-user access key + secret |
| WebDAV (RFC 4918 class 1 + 2) | `internal/proto/webdav` | 8071 | HTTP Basic |

**Each protocol is our own implementation** (operator's rule): no FTP, TFTP, S3 or WebDAV library.
Only HTTP uses a framework (Gin). Standard library is fine everywhere (`net`, `net/http`,
`encoding/xml`, `crypto/*`). WebDAV and S3 are `net/http.Handler`s on their own listeners, not Gin.

## Architecture (hexagonal; dependencies point inward)

```
cmd/fssd                composition root: flags, wiring, the protocol supervisor's listeners
internal/core/fsys      Tree — one share, confined; Clean; the errors (DONE — read it)
internal/core/auth      Authenticator, Principal, Secret, ErrDenied/ErrLocked (DONE — contract)
internal/core/shares    Directory, Protocol, View, ErrNoShare (DONE — contract)
internal/core/...       accounts, share config, drives, protocol settings, supervisor (panel work)
internal/adapters/localfs  fsys.Tree over a directory (DONE): no symlink is ever followed
internal/adapters/...   config store (JSON, atomic rename), minikern volumes (/proc/volumes + mount(2))
internal/proto/ftp|tftp|s3|webdav   one package per protocol, depending only on core contracts
internal/api            Gin: the panel, its JSON API, the HTTP file access
web/                    the panel's embedded HTML/JS/CSS (`embedsrcs`)
test/cve, test/e2e      black-box suites (Rule 25)
```

**The contracts every protocol uses** (`internal/core/{fsys,auth,shares}`): a protocol signs a
caller in through `auth.Authenticator`, asks `shares.Directory` for the shares it may see over that
protocol (`Shares`) and for one as an `fsys.Tree` (`Open`; TFTP: `Boot`), and does everything
through the Tree. A protocol never touches `os` for share files, never reads the configuration, and
never keeps a password. `fsys` errors map to the protocol's own codes; an unknown error is a generic
server error with **no path or OS text in it**.

**The protocol server contract** — each `internal/proto/<p>` package exports:

```go
type Config struct { ... }                       // models.go: addresses, limits, timeouts
type Deps struct {                               // models.go
    Directory shares.Directory
    Auth      auth.Authenticator
    Log       *slog.Logger
}
func New(cfg Config, deps Deps) Server           // returns the interface (Rule 7.2)
// interfaces.go:
type Server interface {
    Serve(ctx context.Context, ln net.Listener) error   // TFTP: (ctx, pc net.PacketConn)
}
```

`Serve` returns when `ctx` ends, having closed the listener and every connection it opened
(goroutines tracked by a WaitGroup, Rule 20). The supervisor in `cmd/fssd` opens the listener, so a
protocol is started, stopped and moved to another port without a restart.

## `/proc/volumes` — the kernel's drive list (minikern)

One line per volume on every attached disk, space-separated, `-` for an empty field, spaces in a
label written `\040` (as `/proc/mounts` does):

```
<name> <fstype> <label> <uuid> <bytes> <mountpoint> <flags>
mmcblk1p1 vfat BOOT 1A2B-3C4D 536870912 /boot rw,boot
mmcblk1p2 xfs ROOT 0d3f5c1e-... 31104958464 / rw,root
nvme0n1p1 xfs DATA 9e1c...-... 512105932800 - -
```

`fstype` is `xfs`, `vfat` or `unknown`; `flags` is a comma list of `rw`/`ro` (mounted only),
`boot` (the partition the firmware boots from), `root` (the system). fssd hides `boot` volumes.
Mounting: `mount("/dev/<name>", "/volumes/<dir>", "<fstype>", MS_RDONLY or 0, "")`, needing root;
`umount2("/volumes/<dir>", 0)` answers `EBUSY` while a file on it is open. Volumes of the root's
disk are mounted at boot (`/volumes/<label>`); other disks' volumes are listed unmounted until
something mounts them. On a Linux PC there is no `/proc/volumes`: the drives adapter reports the
host's mounts read from `/proc/self/mountinfo` and refuses to mount (development only).

## Rules that bite here

- **The board is slow.** bcrypt cost 10 (~0.5 s there) — WebDAV and S3 authenticate every request,
  so the Authenticator caches a successful check under an HMAC of (user, password) with a
  process-random key for 5 minutes; never the password itself.
- **No symlinks, no `..`, no reserved area** — `fsys.Clean` and `localfs` own this; a protocol only
  maps its own name syntax (FTP's CWD-relative paths, S3 keys, WebDAV hrefs with percent-encoding)
  to a Tree name and hands it over. Percent-decoding happens once, before Clean.
- **Bounded everything** (Rule 25 DoS class): connection caps per protocol and per address, idle and
  handshake deadlines, header/line/XML size limits, PROPFIND depth infinity refused, S3 list page ≤
  1000, multipart parts ≤ 10,000, TFTP sessions capped.
- **Secrets** (Rule 22): passwords only as bcrypt hashes; S3 secrets sealed with
  `//lib/go/sealed` under a key file (0600) and handed out as `auth.Secret` for one signature
  check, then zeroed. Nothing secret in logs or error strings.
- **Tests never need the board, the network or root.** Protocol tests run a real server on
  `127.0.0.1:0` against `localfs` in `t.TempDir()` and fake `Directory`/`Authenticator`s.
