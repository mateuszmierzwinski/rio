# QMC — the Quokka Management Console

A text-mode console for a **StarFive VisionFive 2 running `minikern`**, and
`qmcd`, the daemon on the board that answers it. In the spirit of the
Solaris Management Console, wearing Lazurite's clothes: the same shared
`termkit` widgets, a grey menu bar, a framed window, a status line of keys.

> **This link is not authenticated and not encrypted.** Anyone who can
> reach the board can read everything it reports. That is acceptable on a
> bench LAN with one board on it and nowhere else — see
> [ROADMAP.md](ROADMAP.md) §1, which says what is required before it is.

**Neither half is part of the kernel and neither is ever shipped as one.**
`qmcd` is an ordinary static Go binary for `linux/riscv64` that the kernel
loads like any other program; it reads `/proc` and the kernel neither knows
nor cares that it exists. Same arrangement as
[`boardfs`](../boardfs/README.md), and the same reason: an instrument that
needs the thing it measures to be modified for its benefit is not one.

```
┌──────────────── this workstation ────────────────┐      ┌──── VisionFive 2 ────┐
│  qmc  ──► boardapi ──► HTTP/JSON over TCP  ──────┼─────►│  qmcd                │
│   └── console (termkit widgets, Terminal port)   │      │   ├── httpd (HTTP/1.1 subset)
└──────────────────────────────────────────────────┘      │   ├── api (controller)
                                                          │   ├── metrics (core)
                                                          │   └── sources: /proc/thermal,
                                                          │       /proc/meminfo, /proc/stat,
                                                          │       the Go runtime
                                                          └──────────────────────┘
```

## What it shows, and what it refuses to pretend

**CPU, memory and temperature** — and, for each of them, either a value or
**the reason there is none**. That is the whole design, and it exists
because of what the board actually is: `minikern` has `/proc/thermal` and,
today, neither `/proc/meminfo` nor `/proc/stat`. A console that showed
`0 %` CPU because a file is absent would be worse than one that shows "no
source", so every metric carries `available` and a note, and the console
draws `n/a` with the reason beside it.

The same honesty applies to whose number it is. `Scope` is `system` or
`daemon`: the processor count is the board's (it is the kernel's answer to
the runtime's question), while the heap figures are **the daemon's own**
and are labelled as such in the protocol, on the screen and in the note.
Reporting a process's heap as a board's memory is the most plausible lie
this console could tell, which is why the distinction is in the wire
contract rather than in the drawing code.

| Metric | Source today | On the board |
|---|---|---|
| `cpu.count` | Go runtime | **works** |
| `cpu.busy_percent` | `/proc/stat` | unavailable — the file does not exist yet |
| `mem.total_bytes`, `mem.used_bytes`, `mem.used_percent` | `/proc/meminfo` | unavailable — the file does not exist yet |
| `temp.celsius` | `/proc/thermal` | **works** (`temp_millidegrees` is the authoritative line) |
| `daemon.heap_bytes`, `daemon.sys_bytes`, `daemon.goroutines` | Go runtime | **works** — the *daemon's*, not the board's |

ROADMAP.md §2 lists exactly what the kernel has to grow for the other rows
to start answering. On this workstation the picture is the mirror image —
`meminfo` and `stat` answer and `/proc/thermal` does not — which is how
the unavailable path is exercised in both directions.

## The protocol

HTTP/1.1, JSON, versioned in the path. Two endpoints, both `GET`:

| Request | Answer |
|---|---|
| `GET /v1/metrics` | a snapshot: the board's name, the daemon's uptime, and a list of metrics |
| `GET /v1/health` | `{"api":1,"ok":true,"uptime_ns":…}` |

```console
$ curl -s http://192.168.86.247:9910/v1/metrics | head -c 300
{"api":1,"board":"visionfive2","uptime_ns":5156678192,"metrics":[{"key":"cpu.count",
"label":"Processors","unit":"count","scope":"system","source":"go runtime",
"available":true,"value":32,"note":"as the kernel offers them to the daemon"}, …
```

**Why JSON over HTTP.** A management console shows a set of named numbers
that will grow — load, tasks, charts — and a self-describing document
absorbs that without either end being taught a new line format. HTTP also
means the board can be interrogated with `curl` from anything on the LAN,
which matters when the question is whether the board is answering at all.
`boardfs`'s line protocol is the better choice for a file service and the
worse one here.

**What is deliberately absent from every answer:**

- **No build version.** A version names the defects that apply, and every
  caller is anonymous (Rule 28.3). `api` is the *protocol's* version — a
  compatibility fact, not an inventory.
- **No `Date` header.** The board has no real-time clock. HTTP forbids an
  origin server without a reliable clock from inventing one, and `uptime_ns`
  is the daemon's own uptime for the same reason: a wall-clock timestamp
  from the board would be seconds since boot formatted as a date. The
  console stamps arrival with its own clock.
- **No `Server` header**, and no refusal that quotes the request back.

**Why the daemon does not use `net/http`.** `internal/httpd` is a
hand-written subset: read a request line, skip the headers, answer one
document, close. `net/http` fans out a goroutine per connection and keeps
keep-alive timers and idle state; the board runs a from-scratch kernel, and
"stock Go binaries run" is a different claim from "every corner of the
standard library behaves". `boardfs` made the same call for the same
reason. The consequences are deliberate: one connection at a time, and
therefore a deadline on every connection so that a slow client costs one
timeout rather than the board's availability.

The **host** side has no such worry and uses the standard `http.Client`,
with keep-alives off — an idle pooled socket to a board that has since
rebooted fails the *next* request, which would turn one power cycle into
two failures and a confusing one at that.

## Running it

On this workstation, against a board:

```bash
bazel run //tools/qmc/cmd/qmc -- -addr 192.168.86.247:9910
bazel run //tools/qmc/cmd/qmc -- -addr 192.168.86.247:9910 -once   # one reading, as text
```

Build the board binary (static `linux/riscv64`) and copy it over:

```bash
bazel build //tools/qmc/cmd/qmcd
file bazel-bin/tools/qmc/cmd/qmcd/qmcd_/qmcd
# ELF 64-bit LSB executable, UCB RISC-V, double-float ABI, statically linked
```

On the board:

```bash
./qmcd                       # serves :9910
./qmcd -print                # one snapshot to the serial console, nothing listening
./qmcd -once                 # serve one connection and exit, for a scripted check
```

`qmcd` also builds for this workstation as `qmcd_host`, which is how the
suites and a curious person run it without a board:

```bash
bazel run //tools/qmc/cmd/qmcd:qmcd_host -- -addr 127.0.0.1:19910 -name bench
```

### Keys

Lazurite's keys, adapted to a program that watches a machine rather than
editing files.

| Key | What it does |
|---|---|
| `F1` | About — including the warning about the unauthenticated link |
| `F2` | read now (and cancel any backoff wait) |
| `F3` | change the board's address, and reconnect to it |
| `F5` | pause / resume the automatic reading |
| `F10` | the menu bar; `Alt+`letter opens a menu directly |
| `Alt+X`, `Ctrl+Q` | leave |
| `Esc` | close a dialog |

### When the board goes away

It will: a development board is power-cycled, reflashed and crashed, so
being unreachable is ordinary rather than exceptional, and the console
treats it that way.

- the last figures **stay on screen with their age showing**, in warning
  colours — stale numbers that say they are stale beat a blank window;
- the header says `UNREACHABLE:` and why; the window's bottom edge counts
  down to the next attempt and numbers it;
- attempts continue **on their own**, waiting `-retry` and doubling up to
  `-backoff` (1 s → 15 s by default) — it never gives up, because a board
  that comes back after an hour must not need the console restarted;
- the first answer after an outage says `reconnected`, and the interval
  goes back to normal;
- `F2` tries immediately whatever the countdown says.

Verified live, both ways: killing the daemon takes the console to
`UNREACHABLE … retrying in 3s · attempt 7`, and restarting it brings the
figures back with no key pressed.

## Flags

### `qmc`

| Flag | Default | Meaning |
|---|---|---|
| `-addr` | `192.168.86.247:9910` | the board's `host:port` |
| `-interval` | `2s` | how often to read a board that is answering |
| `-timeout` | `3s` | how long one reading may take |
| `-retry` | `1s` | the wait before the first retry |
| `-backoff` | `15s` | the longest wait between retries |
| `-once` | | print one reading as text and exit; needs no terminal |
| `-log` | | write diagnostics to a file (they are discarded otherwise, because the screen belongs to the console) |
| `-version` | | print the version and exit |

### `qmcd`

| Flag | Default | Meaning |
|---|---|---|
| `-addr` | `:9910` | where to listen |
| `-name` | the kernel's hostname | what to call this board |
| `-thermal` | `/proc/thermal` | the file the die temperature is read from |
| `-meminfo` | `/proc/meminfo` | the file the memory figures are read from |
| `-stat` | `/proc/stat` | the file the processor times are read from |
| `-ps` | `/proc/ps/by-pid` | the directory the process table is read from (one directory per pid; the snapshot's `processes`, or `processes_note` saying why there is none) |
| `-timeout` | `5s` | how long one connection may take, read and write |
| `-once` | | serve one connection and exit |
| `-print` | | write one snapshot to standard output and exit |
| `-version` | | print the version and exit |

The three file flags are there because the sources are *named places*: on a
kernel whose figures move to another path, nothing needs rebuilding, and a
test can point a source at a file it wrote.

## Architecture

Hexagonal, with the dependencies pointing inward. `internal/metrics` is the
core and imports nothing — not even the wire package.

| Package | Role |
|---|---|
| `internal/proto` | the wire contract both ends agree on: paths, API version, JSON shapes. Standard library only, because it is the one package that is linked into *both* binaries |
| `internal/metrics` | the core: sources, snapshots, and the honesty rule that a declared metric with no value is reported as unavailable with its reason |
| `internal/api` | the controller: a path table of named route structs, and the core→wire transforms |
| `internal/httpd` | the daemon's transport: the HTTP/1.1 subset, its bounds and its deadlines |
| `internal/adapters/procsource` | `/proc` readers behind the core's `Source` port, each with a `Files` port so that a *missing* file is testable |
| `internal/adapters/runtimesource` | what the Go runtime knows, scoped honestly, plus the daemon's uptime clock |
| `internal/adapters/boardapi` | the host's HTTP client, behind the console's `Board` port |
| `internal/console` | QMC itself: the ports, the loop, the reconnect policy, the drawing |
| `internal/version` | `MAJOR.MINOR.BUILD` from `//:version.bzl` and Bazel's stamp, read by both binaries |

The UI is built from **`//lib/go/termkit`** — `term` (cells, keys,
frames) and `ui` (the menu bar, framed windows, dialogs, the status line) —
the same packages Lazurite is built from, which is what makes QMC look like
it. Splitting this project into its own repository later would mean
vendoring those two packages, as Lazurite's own `export.sh` does.

## Tests

```bash
bazel test //tools/qmc/...            # 12 targets, including the CVE suite
```

Everything the console touches is a port, so the reconnect behaviour — which
on a bench needs a power switch — is driven from a test by a board that
returns an error and a clock the test moves by hand. `test/cve` is the
security regression suite (Rule 25): it starts the real daemon stack on a
loopback socket and attacks it with raw TCP (arbitrary file read, request
smuggling, CRLF injection, header floods, slow clients, disclosure), and
points the real console at a hostile stand-in daemon (terminal escape
injection, unbounded bodies, strange documents). Read its package comment
for the class list and for what is **not** covered and why.

Coverage for SonarQube: `./gen_coverage.sh` (Bazel's LCOV converted to a Go
coverprofile — see `ORG.md` §4).
