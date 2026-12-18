# Security posture — netfs

What the scanners found, newest first — one entry per run of
`$MONOREPO/gen_security_posture.sh tools/netfs` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.

## 2026-11-01 — 1.0.1793505904

| Check | Result |
|---|---|
| run | complete |
| not loaded | 3 package(s) could not be loaded on this host and were NOT read by go vet, govulncheck or golangci-lint (see `.secscan/unloadable.txt`) |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 3 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

Run for **`OP_CHMOD`** (the kernel's `chmod` on an export): `Store.Chmod` over `os.Root.Chmod` and `chmodHandler`, which refuses any bit above 0777 with `EPERM` before the store is reached — a board client must not be able to make a setuid file owned by the account netfsd runs as — and which `-readonly` refuses with the other mutations. New code at zero on every scanner that read it. The three packages that import the Bazel-generated `netfspb` (`service`, `proto`, `cmd/netfsd`) are not loadable by the `go.mod` tools, as in every entry before; `service`, where the handler lives, is covered by the race run (`service_test`: chmod applied, four special-bit modes refused before the store, every mutation refused read-only) and gosec/semgrep, which read files. `fsadapter_test` checks chmod cannot reach outside the root by `..`, an absolute path or a symlink. Backlog unchanged: none. **SonarQube**: the table says "not read" because the project had no `sonar-project.properties`; Rule 24 requires one beside a `go.mod`, so it was added with `gen_coverage.sh` (Bazel coverage → coverprofile) after this run, and the first scan reads gate **OK, 0 issues, 59.6% coverage**.

## 2026-10-29 — 1.0.1793308287

| Check | Result |
|---|---|
| run | complete |
| not loaded | 3 package(s) could not be loaded on this host and were NOT read by go vet, govulncheck or golangci-lint (see `.secscan/unloadable.txt`) |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 3 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

Re-run after the toolchain moved to **Go 1.27.3** everywhere (host `~/go/go_current`, `MODULE.bazel` `go_sdk.download`, rules_go 0.65.0, gazelle 0.51.3, `golang.org/x/net` v0.62.0) and the scanners were rebuilt with it (golangci-lint 2.15): **govulncheck 0 reachable**. The stdlib backlog in the entries below is closed. Every scanner at zero for the loaded packages; the three Bazel-only packages are unchanged.

## 2026-10-29 — 1.0.1793304488

| Check | Result |
|---|---|
| run | complete |
| not loaded | 3 package(s) could not be loaded on this host and were NOT read by go vet, govulncheck or golangci-lint (see `.secscan/unloadable.txt`) |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 3 called by this code; 43 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 3 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

Re-run after the fixes triaged in the entry below: gosec 1 → 0; every scanner at zero for the loaded packages. The three Bazel-only packages and the go1.26.9/.10 stdlib items are unchanged and carried as in the entry below.

## 2026-10-29 — 1.0.1793304358

| Check | Result |
|---|---|
| run | complete |
| not loaded | 3 package(s) could not be loaded on this host and were NOT read by go vet, govulncheck or golangci-lint (see `.secscan/unloadable.txt`) |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 3 called by this code; 43 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 3 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

Run during the post-quick_run security pass (new project; first entry).

- **Fixed in the code reviewed before this run:** client allowlist (`-allow`), `-readonly`, connection limit + idle deadline + accept backoff, gRPC message/stream limits, file-size / listing / path caps, errno mapping (root escapes → `EACCES`), offsets past `MaxInt64` refused, FIFOs/devices refused; README security section. Tests `service_test`, `fsadapter_test`, `netfsd_test`; race clean.
- **gosec G104** `guard.go:89` (unchecked `Close` of a refused connection): fixed after this run (`_ =` with reason).
- **Not loaded (3 packages):** they import the generated `netfspb`, which exists only under Bazel (`go_proto_library`), so `go vet`/`govulncheck`/`golangci-lint` did not read them; they are covered by the Bazel build with `-Werror`-equivalent vet in rules_go and by the race run. Accepted; noted so the zeros above are not over-read.
- **Stdlib (govulncheck):** the scanners read the host toolchain (go1.26.0); the binaries are built by Bazel with go1.26.8 (`MODULE.bazel` `go_sdk.download`), which already contains every fix up to .8. What remains is fixed in go1.26.9/.10: the net/http HTTP/1 and HTTP/2 server/transport issues, net/textproto, crypto/tls ECH, crypto/x509 distrust, html/template, and GO-2026-6604 (`os.Root` junctions — Windows only, not reachable on Linux). **Fix = raise `go_sdk.download` to 1.26.10**, a monorepo-wide toolchain change left to the operator (it rebuilds every project); backlog until then.
