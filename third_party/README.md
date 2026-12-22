# third_party

Vendored, in-tree copies of external source we depend on but want to survive
upstream disappearing or changing. Each entry is a faithful (optionally pruned)
copy with a `PROVENANCE.md` recording the upstream URL, the pinned commit, the
vendoring date, the license, and what was kept vs. dropped.

These are **not** resolved as remote dependencies — the bytes here are the
source of truth. Bazel builds them via hand-maintained `BUILD` files (gazelle is
not run over this monorepo).

> **Two vendoring locations.** This root `third_party/` holds non-Go and
> root-level third-party (like the `go/miqt` CGo bindings, built outside the Go
> workspace graph). **Vendored Go modules that the rest of the tree imports by
> importpath live at `src/go/thirdparty/<name>` instead** — kept inside `go.work`
> so they participate in the single unified dependency graph (e.g. the pruned
> Prometheus `tsdb` fork used by APM). See `src/go/thirdparty/README.md`.

| Path | What | License | Notes |
|---|---|---|---|
| `go/miqt` | Qt 6 bindings for Go (CGo) — Purpurite native GUI | MIT (binding); Qt = LGPLv3 | dynamic-link only; see its `PROVENANCE.md` |
| `c/owl` | OWL, an open Apple Wireless Direct Link (AWDL) daemon — GlassDrop's root half | GPL-3.0-or-later; radiotap ISC | a separate program, never linked; patched (link down, plain-monitor fallback), see its `PROVENANCE.md` |
| `c/musl` | musl 1.2.5, a static C library — minikern's user space (`musl_binary`) | MIT | riscv64 + generic arch only, unpatched; built by `BUILD`/`musl.bzl` the way its Makefile builds it |
| `c/wayland` | libwayland 1.26.0 and xdg-shell (wayland-protocols 1.50): the client and server libraries Wayland programs and displayd use | MIT | transport changed to RIO's whole messages (ports on the board); protocol code generated and committed; see its `PROVENANCE.md` |
| `c/weston_clients` | weston 16.0.2's `simple-shm`, the unmodified Wayland test client | MIT | four files, byte for byte; see its `PROVENANCE.md` |
| `fonts/go` | The Go fonts — the desktop's text until 2026-12-22, Go Mono for code | BSD-3-Clause | unchanged, from `golang.org/x/image`; see its `README.md` |
| `fonts/inter` | Inter 4.1 (Regular, Medium, SemiBold) — the desktop's text | SIL OFL 1.1 | unchanged, from the v4.1 release; see its `README.md` |
| `c/compiler_rt_builtins` | compiler-rt 21.1.8, the binary128 `long double` routines musl needs on riscv64 | Apache-2.0 WITH LLVM-exception | 17 files + their headers (`clang -MM`), unpatched |

## Adding a vendored dependency

1. Shallow-clone upstream, copy the needed subset under `third_party/<lang>/<name>`.
2. Strip `.git`; keep the upstream `LICENSE`/`COPYING`.
3. Write `PROVENANCE.md` (upstream, pinned commit, date, license, kept/dropped).
4. Wire Bazel with hand-written `BUILD` files and, for Go, a `use` entry in
   `go.work` if the module must resolve for `go` tooling.
