# Security posture — fssd

What the scanners found, newest first — one entry per run of
`$MONOREPO/gen_security_posture.sh userland/quokkaos/fssd` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.

## 2026-12-26 — 1.1.1798287406

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 29 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-26T07:15:52-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change measured: gin v1.12.0 to v1.13.0 in `go.mod` (Binnacle's `gomod:BN9401` in `userland/quokkaos`,
which shares the dependency), with what `go mod tidy` moved beside it. No code of this project changed.

- **Nothing found** by any scanner; the race detector is clean over 29 targets; govulncheck finds nothing.
- **Accepted:** one more `secrets:BN8002` in Binnacle, raised on this file itself: the earlier entry's note
  quotes AWS's published documentation example key by name. Marked a false positive in Binnacle with that
  reason, as the four before it were.

## 2026-12-18 — 1.1.1797608099

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 29 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | not read (the server at http://127.0.0.1:8131 did not answer) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The run: owed under Rule 29.6 since the x/crypto bump; the first under RIO's key. Measured before the
fixes below.

- **Binnacle** read "did not answer": the server was up, but had never analysed
  `rio.userland.quokkaos.fssd` (the script's message is fixed). First scan: gate OK, 93 % coverage.
- **Fixed:**
  - gin v1.10.0 → v1.12.0 (BN9401), and quic-go v0.59.0 → v0.66.0, which gin 1.11+ pulls in
    (GO-2026-5676, BN9403).
  - The ftp package's `orInt`/`orDuration` are one generic `positiveOr` (S4144); its tests and benchmarks
    were renamed with it.
  - `internal/adapters/volumes/minikern.go` gofmt'd (BN1007); the api test list sorted (BN9002).
- **Accepted:**
  - 4 `secrets:BN8002` are false positives: AWS's published SigV4 documentation key
    `AKIAIOSFODNN7EXAMPLE` and its 2013-05-24 example signatures, used as test vectors. Marked so in
    Binnacle, with the reason.
  - BN9402: modern-go/concurrent's pseudo-version, transitive (gin → json-iterator), won't-fix.
  - 6 hash hotspots marked safe: MD5 and SHA-1 here are S3's ETag, Content-MD5 and x-amz-checksum-sha1,
    which the protocol defines.
- fssd is not deployed on the board, so there is no gate run for it.
- **After:** Binnacle gate OK, 0 open issues, 0 hotspots to review.

## 2026-11-03 — 1.0.1793706403

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 1 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 29 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-03T00:58:00-0800) |

### Triage

After the board integration: uploads extend their response deadline on every read and after a
store (a slow card outlasted it), a TFTP request repeated by the same client no longer starts a
second transfer, mount no longer creates its target, host-mode `/boot` mounts are hidden. One
finding, in this run's new test (`api/transfer_slow_test.go`, an unchecked `Body.Close`): fixed.
Everything else at zero; govulncheck as before (GO-2026-5932, `x/crypto/openpgp`, not imported).

## 2026-11-03 — 1.0.1793696248

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 29 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-03T00:06:34-0800) |

### Triage

Run after the board integration. The only code change since the previous (clean) entry: an upload
or a streamed PUT no longer refuses when the filesystem cannot report its free space (minikern
answers `statfs` for XFS only, so a netfs root gave "internal error"); a full disk still answers
`ErrNoSpace` when written. New test `uploads/usage_test.go`. Every scanner is at zero; govulncheck's
one entry is GO-2026-5932 in `x/crypto/openpgp`, not imported by fssd (accepted, as before — the
fix is the repository-wide x/crypto bump). SonarQube re-scanned at this code after the run
(08:58 UTC): 0 issues, 0 hotspots, gate OK, new-code coverage 86.5 %.

## 2026-11-03 — 1.0.1793693311

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 29 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-03T00:06:34-0800) |

### Triage

Clean on every scanner; this is the state the round finishes in.

- **The one change since the run below:** gosec G101 on `paramCredential`
  (`internal/proto/s3/sigv4.go`), the constant naming the `X-Amz-Credential`
  query parameter, now carries `#nosec G101` with that reason: it is the name
  of a parameter, not a credential.
- **govulncheck — 1 in required modules, not called; accepted, repository-wide.**
  GO-2026-5932 is `golang.org/x/crypto/openpgp` (unmaintained, unsafe by
  design) in x/crypto v0.58.0. fssd imports no `openpgp` package (Symbol and
  Package results: none), so no fssd code path reaches it. The fix is a newer
  x/crypto for the monorepo's single dependency graph (`go.work` /
  `MODULE.bazel`), an operator decision outside this project.
- **SonarQube** (run just before this entry, Rule 29 order): 0 open issues,
  0 hotspots, quality gate **OK** — new-code coverage 88.0 % (threshold 80),
  new duplication 0.0 %, new violations 0; overall coverage 92.6 % of 14.4k
  lines.
- New code held to zero (Rule 29.3): every finding of this round is fixed or
  carries an individual reason at its line.


## 2026-11-03 — 1.0.1793693150

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 1 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 29 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-03T00:03:47-0800) |

### Triage

Run after the SonarQube fixes listed in this triage, to measure
the code that would ship rather than the code of the entry below.

- **gosec 1 high — fixed after this run.** G101 "potential hardcoded
  credentials" on the new constant `paramCredential = "X-Amz-Credential"`,
  introduced by the Sonar S1192 fix in `internal/proto/s3/sigv4.go`. A false
  positive (the name of a SigV4 query parameter, matched by its spelling);
  annotated `#nosec G101` with that reason, and the run above is clean.
- **govulncheck** — the same not-called x/crypto `openpgp` advisory,
  accepted as triaged above.
- **SonarQube 0 issues, gate OK**, read from the analysis of 00:03:47.
  The first scan (between the entry below and this one) had raised **20
  issues**, all fixed:
  - go:S1192 duplicated literals ×17 — named constants for the panel's routes
    and pages (`filesRoute`, `sessionRoute`, `uploadRoute`, `loginPage`,
    `setupPage`), header names and media types (`headerCSP`,
    `headerCacheControl`, `typeOgg`, `typeText`) in `internal/api`; the
    response headers in `internal/proto/s3/output.go` and
    `internal/proto/webdav/output.go`; the SigV4 parameters in
    `internal/proto/s3/sigv4.go`; and in `internal/compose` the seven
    `fmt.Errorf("%w: %w", ErrBuild, err)` became one `buildError` in
    `errors.go` (with a test).
  - go:S3776 cognitive complexity of `TestValidators`
    (`internal/core/protocols/protocols_test.go`) — split in three, and the
    host/region cases gained a non-ASCII host and an underscore region, which
    exercise the new `strings.Trim` validators.
  - go:S1186 empty `activeOpener.close` (`internal/proto/ftp/data.go`) — it
    has nothing to release; now documented as such.
- **Coverage pipeline** (`gen_coverage.sh`): the old script wrote the LCOV
  `SF:` paths repo-relative (`userland/quokkaos/fssd/...`) and the raw hit
  counts under `mode: set`. Rewritten on the ORG.md §4 pattern: the module
  prefix `mattmierzwinski.com/` is put in front (Sonar matches by import
  path), counts are clamped to 0/1, and it runs from any directory. Sonar now
  maps every file but `web/embed.go`, which `sonar.exclusions` leaves out on
  purpose.


## 2026-11-03 — 1.0.1793692854

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 29 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), ? hotspot(s) to review, quality gate ? (analysis of ?) |

### Triage

Re-run after fixing everything in the entry below: every scanner but
govulncheck at zero; SonarQube had not yet been run (Rule 29 orders it last),
so its row is the server's answer for a project with no analysis.

- **govulncheck — 1 in required modules, not called; accepted.**
  GO-2026-5932, `golang.org/x/crypto/openpgp` in x/crypto v0.58.0. fssd
  imports no `openpgp` package and govulncheck finds no symbol or package of
  fssd reaching it. The fixed x/crypto is a pseudo-version of the monorepo's
  one shared dependency graph (`go.work`, `MODULE.bazel`); bumping it is a
  repository-wide operator decision, not this project's.
- **gitleaks 0** — through the new `.gitleaksignore` (see the entry below).
- **Race detector**: 29/29 targets, no data race.
- Everything else that was accepted is accepted *at its line*, with the
  reason in the annotation; the list is in the entry below.


## 2026-11-03 — 1.0.1793692459

| Check | Result |
|---|---|
| run | complete |
| `golint` | 4 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 8 high, 19 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 8 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 26 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 29 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), ? hotspot(s) to review, quality gate ? (analysis of ?) |

### Triage

First run on fssd. All of it is new code (Rule 29.3), so every finding was
fixed or justified individually at its line.

**Fixed**

- **golint 4**: the GoDoc of `DefaultPolicy` in `internal/core/authn`,
  `internal/core/sessions`, `internal/core/uploads` and of `ErrNoShare` in
  `internal/core/shares/errors.go` now start with the name.
- **golangci-lint 26 → 0.**
  - errcheck ×16: every unchecked deferred `Close` (and one `os.Chmod` in
    `test/cve`) is an explicit discard, `defer func() { _ = f.Close() }()`,
    where the handle was only read — `localfs_test.go`, `store/atomic.go`
    (fsync's error is already checked), `volumes/minikern.go`,
    `api/files_controller.go`, `uploads/finish.go` (after `Commit`, which
    syncs), `webdav/copymove.go`, `webdav/files.go`, the test helpers in
    `tftp`, `webdav`, `test/cve`, `test/stack`. **One was real:**
    `writeChunk` in `internal/core/uploads/service.go` closed the staged file
    after *writing* it and dropped the error, so a chunk could be marked as
    arrived when its bytes might not have landed. It now returns the close
    error (an earlier error wins); two new tests cover it.
  - staticcheck QF1001 ×6 (De Morgan): the five hand-written character-class
    loops (`volumes.validDeviceName`, `fsys.ValidStageKey`,
    `protocols.ValidHost`, `protocols.ValidRegion`, `sessions.TokenShapeOK`)
    became `strings.Trim(s, <alphabet>) == ""` against a named alphabet
    constant — same sets, non-ASCII still refused; `localfs.listable` reads
    `!regular && !dir`.
  - staticcheck QF1008 ×2: `deadlineConn` sets deadlines through the
    embedded conn directly (`internal/proto/ftp/transfer.go`).
  - staticcheck SA4000 ×2: the limiter tests called `acquire`/`admit` twice
    in one `||` on purpose (they have side effects); the three calls are now
    named results checked together.
- **gosec G115 `uploads.SetBit`** (`int64 → uint` shift count): now
  `1 << (i & 63)`, no conversion (and `HasBit` likewise).
- **gosec G124 / semgrep cookie-missing-secure ×2** (`internal/api/cookies.go`):
  the two identical cookie writers are one `writeSessionCookie` (Rule 5), so
  there is one site to reason about — see Accepted.
- **gosec G301 ×2 in `test/stack`**: test share directories are 0750.
- **gofmt**: `test/stack/stack.go` was not formatted.

**Accepted, each annotated at its line with the reason**

- **G115 ×5 more.** `tftp/utils.go resolveAck` and `tftp/transfer.go
  readBlock`: the `uint16` truncation *is* RFC 1350's block-number wrap past
  65535. `tftp/transfer.go sendNew`: the window is ≥ 1 (`fitWindow`) and
  capped. `volumes/host.go`, `localfs/localfs.go Usage`: statfs block counts
  × block size of any real filesystem (XFS's maximum is 8 EiB) fit `int64`.
  `ftp/utils.go randomOffset`: `n` is a passive-range width, 1 < n ≤ 65535
  (its old `//nolint:gosec` was not a form gosec reads).
- **G124 + semgrep cookie-missing-secure**: the session cookie is HttpOnly
  and SameSite=Strict always and Secure whenever the request is TLS. The
  panel is served over plain HTTP on the LAN (the board has no certificate);
  a forced Secure cookie would never be sent back and nobody could sign in.
- **G304 ×8.** `localfs` (4): share-root paths built only from
  `fsys.Clean`-ed names and opened `O_NOFOLLOW` — this package is the
  confinement. `keyfile` (2): `seal.key` in the operator's `-state`
  directory. `store/atomic.go`: a directory in `-state`, opened only to fsync.
  `volumes/minikern.go readBounded`: the operator's `-volumes` / `-mountinfo`
  path (a /proc file). None is request input.
- **G302 ×4 / G301 ×3.** `localfs` file 0644 / directory 0755: share content
  is the drive owner's ordinary data; access control is fssd's per-share ACL,
  and owner-only modes would lock the drive's owner out when it is used
  elsewhere. `store.go` Chmod 0700: a directory — owner-only already, the x
  bit is what lets the owner enter it (G302 assumes a file).
  `volumes/minikern.go` mount point 0755: once mounted, the drive's own root
  mode applies; 0755 is the /mnt convention.
- **semgrep use-of-md5 ×4 / use-of-sha1 ×1** (`internal/proto/s3`): S3's ETag
  and `Content-MD5` are MD5 by definition, and SHA-1 is the client-chosen
  `x-amz-checksum-sha1`. Integrity checksums the protocol fixes, not
  security primitives; signatures are HMAC-SHA256 (SigV4). `nosemgrep` with
  the rule id beside the existing `#nosec G401`.
- **semgrep detected-bcrypt-hash** (`internal/core/authn/authenticator.go`):
  `dummyHash` is a bcrypt hash of a random string nobody knows, compared
  against for an unknown user so the timing does not tell which names exist.
  It opens no account.
- **gitleaks 1** (`internal/proto/s3/harness_test.go:34`, `aliceSecret`): a
  made-up secret for a fake test user (its tail is AWS's published SigV4
  documentation example key); never issued by anything, and the tests assert
  it never appears in responses or logs. Allowlisted by fingerprint in the
  project's own `.gitleaksignore` (the repository convention — `apm`,
  `purplemail` and others do the same) rather than altering the test vector.
- **govulncheck 1, not called** — x/crypto `openpgp`, triaged in the entry
  above.

