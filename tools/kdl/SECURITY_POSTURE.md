# Security posture — kdl

What the scanners found, newest first — one entry per run of
`./gen_security_posture.sh tools/kdl` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.

## 2026-12-19 — 1.1.1797680016

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 2 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-19T06:33:17-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

Second run, with Binnacle's analysis there to read: nothing found by any scanner, coverage of the core 94.8 %.
Nothing to fix or accept.

## 2026-12-19 — 1.1.1797679983

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 2 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | not read (the server at http://127.0.0.1:8131 has no analysis of rio.tools.kdl: run gen_binnacle.sh first) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

First run, before the project existed in Binnacle. Nothing was found, so nothing was fixed or accepted. What the
suite checks is in `test/cve`: terminal escape sequences from the board, a second command inside one, a board that
talks for ever, and one that says nothing.
