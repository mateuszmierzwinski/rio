# Security posture — sealed

What the scanners found, newest first — one entry per run of
`$MONOREPO/gen_security_posture.sh lib/go/sealed` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.

## 2026-10-16 — 1.0.1792128842

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 42 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 1 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-10-15T22:24:30-0700) |

### Triage

First entry. Promoted 2026-10-16 from scheduled_workers' `vaultcrypto`, plus the associated-data variant (`Seal`/`Open` bound to a name); consumers: scheduled_workers, pocketd. Clean. **govulncheck — repository-wide, open.** Every advisory counted here is in the Go standard library as the scanner's host `go` (1.26.0) sees it, or in `golang.org/x/net` 0.59.0; none is in this library's code. Bazel builds with the 1.26.8 SDK, so only the advisories fixed in 1.26.9 apply to shipped binaries. The fix is the open repository-wide item: `go_sdk.download` to 1.26.9 and `x/net` to 0.60.0 for the whole graph.
