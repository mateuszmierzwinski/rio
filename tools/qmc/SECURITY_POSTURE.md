# Security posture — qmc

What the scanners found, newest first — one entry per run of
`$MONOREPO/gen_security_posture.sh tools/qmc` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.

## 2026-10-24 — 1.0.1792883881

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 27 called by this code; 12 more in required modules, not called |
| `gosec` | 0 high, 2 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 12 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-10-24T16:17:36-0700) |

### Triage

The second run of the project's first day, after fixing both findings of
the run below. **This is new code — the whole project is — so Rule 29.3's
"held to zero" applies to all of it, and there is no pre-existing backlog
to separate out.**

**Fixed since the previous entry:**

- `golint`: `console.Sections` returned `[]section`, an unexported type
  from an exported function — a result nothing outside the package could
  name. The type is now `console.Section`.
- `golangci-lint` (`unused`): `deadAddress` in `test/cve/cve_test.go` was
  left behind when its test was rewritten to kill a real daemon instead of
  dialling a closed port. Removed. Worth noting as a class rather than a
  slip: a helper orphaned by a rewritten test is dead weight the next
  reader has to evaluate.

**Accepted, with reasons:**

- **`gosec` G304 ×2, "potential file inclusion via variable"** —
  `procsource.osFiles.ReadFile` and `cmd/qmc`'s `diagnostics`. Both open a
  path that comes from a **flag**, set by the operator who is already
  running the binary, and neither is reachable from the network. That last
  part is not an assertion: `test/cve`'s
  `TestNoRequestCanMakeTheDaemonReadAnotherFile` and
  `TestARequestCannotChangeWhatIsMeasured` prove that no request can choose
  or influence a file, with a canary file beside the ones the daemon reads
  that must never come back. The paths are flags on purpose (ROADMAP §2:
  the kernel's figures may land elsewhere), so making them constants would
  trade a real capability for a scanner line.
- **`govulncheck`: 27 "called by this code"** — every one of them is a
  **standard-library** advisory for the toolchain on this machine
  (`go1.26.0`, with fixes in `go1.26.9`/`go1.26.10`), not a defect in
  QMC's own code, and not a dependency this project pins: it has no
  third-party dependencies at all. It is therefore a **repo-wide toolchain
  fact** — every Go project scanned on this machine shows the same list —
  and the fix is not in this project: bump `MODULE.bazel`'s
  `go_sdk.download` (now 1.26.8) and the operator's local Go to ≥1.26.10.
  Flagged for the operator rather than worked around here.

  What the exposure actually is, checked rather than assumed with
  `go list -deps`:

  - **`qmcd`, the board binary, links none of the flagged packages** — no
    `net/http`, no `crypto/tls`, no `crypto/x509`, no `net/url`, no
    `mime/*`. That is a consequence of the hand-written HTTP subset in
    `internal/httpd` rather than a coincidence, and it is the stronger half
    of the answer: the thing exposed on the LAN does not contain the code
    these advisories are about.
  - **`qmc`, the console, does link `net/http`** (and `crypto/tls` and
    `crypto/x509` with it, although it speaks plain HTTP/1.1 and never
    TLS). Its exposure is to a **hostile board** — which ROADMAP §1 already
    states plainly is possible today, because nothing identifies either end
    to the other. The console's own hardening against that (bounded bodies,
    refused documents, escape sequences that cannot reach the terminal) is
    tested in `test/cve`; a stdlib fix is still the right answer and the
    toolchain bump above is it.

**Not a finding, and stated so it is not mistaken for one:** the daemon is
unauthenticated and unencrypted by the operator's decision for this first
version. No scanner reports it, because no scanner can. It is ROADMAP.md
§1, it is in the README, the daemon prints it on start-up and the console
carries it in the About box — and `test/cve` pins the blast radius (read
only, two endpoints, no method but GET) so that adding anything that writes
breaks a test.

## 2026-10-24 — 1.0.1792883787

| Check | Result |
|---|---|
| run | complete |
| `golint` | 1 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 27 called by this code; 12 more in required modules, not called |
| `gosec` | 0 high, 2 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 1 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 12 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-10-24T16:15:40-0700) |

### Triage

The project's first run, taken as soon as the code and its tests were
green. Two findings, both real and both small: an exported function
returning an unexported type (`golint`), and a test helper orphaned by a
rewrite (`golangci-lint`). Both are fixed in the entry above, which is a
second run rather than a regenerated one (Rule 29.1) — an entry is never
deleted to make the file open on a better result.

The `gosec` and `govulncheck` counts are unchanged between the two runs
and are triaged in the entry above: two configured-path opens that no
request can reach, and a list of standard-library advisories belonging to
the machine's Go toolchain rather than to this project.
