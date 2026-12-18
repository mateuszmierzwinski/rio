# Security posture — goregress

What the scanners found, newest first — one entry per run of
`./gen_security_posture.sh tools/goregress` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.

## 2026-12-18 — 1.1.1797611900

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
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-18T01:50:04-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: the bridge adapter keeps the power off for 10 s instead of 4. After minikern had powered itself
off through SBI, 4 s left the board silent at power-on (2 of 2); 10 s brought it back and the gate passed
39/39 (`docs/gpu/BRINGUP_LOG.md#2026-12-18-a1-4`).

- Every scanner reports zero, and no race was found.
- **Binnacle:** the line above is the morning's analysis, read before this run's scan. The new scan's gate
  first said **ERROR**: coverage on new code was 78.8 % against an 80 % bar. The cause was
  `DefaultBaseline()` (`baseline.go`, 0 %): the definition of what the gate checks had no test, so an edit
  that checked less would have passed silently. `baseline_test.go` now pins Matt's confirmed baseline
  (B6.1): the five services, the two HTTP endpoints, 35 uniquely named commands, absolute `-h` paths with
  stdin closed, and a fresh table on every call. Rescan: coverage 94.2 %, gate OK, 0 issues.

## 2026-12-18 — 1.1.1797576652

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
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-18T01:50:04-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

**Clean after the x/crypto bump.** Every scanner is at zero, and Binnacle has 0 issues, 0 hotspots and
gate OK (coverage 78.8 %).
- The previous run's single Binnacle finding (`gomod:BN9401`, x/crypto v0.61.0 superseded) was fixed.
  x/crypto moved to v0.62.0 in goregress, quokkaos and fssd together, and that lifted x/net to v0.65.0
  (with x/sys v0.51.0 and x/text v0.45.0, which it needs).
- govulncheck had found no reachable advisory in v0.61.0, so this was hygiene, not an exploitable defect.
- All 120 Go tests in RIO pass on the new versions.
- Nothing accepted, nothing in backlog.

## 2026-12-18 — 1.1.1797576499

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
| Binnacle (the gate, `gen_binnacle.sh`) | not read (the server at http://127.0.0.1:8131 did not answer) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

**Every finding in new code fixed.**
- 3 gosec G104 and 12 golangci-lint errcheck findings: all were unchecked `Close` errors in code this
  project added. One was a real defect: `main.go` dropped the error from closing the JSON result file, so
  a write that failed only at close would have reported success. `writeJSON` now returns it.
- The rest close connections, sessions and response bodies on paths whose result is already decided.
  They are now explicit discards (`_ = x.Close()`), with a comment where the reason is not obvious.
- Tests and the race run still pass.
- Binnacle was not read yet: this project had never been scanned into it, which is what "did not
  answer" meant here. It was scanned after this run.

## 2026-12-18 — 1.1.1797576421

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 3 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 12 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 2 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | not read (the server at http://127.0.0.1:8131 did not answer) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

**First run with every package loaded.**
- The previous run's three unloadable packages are now loaded. The cause was `userland/quokkaos/fssd`
  requiring the workspace library `mattmierzwinski.com/rio/lib/go/sealed v0.0.0` without a `replace`,
  so the native Go tools asked the network for it and failed. In the monorepo the module cache had
  hidden this. fssd now carries `replace … => ../../../lib/go/sealed` (ORG.md §6 convention), and Bazel
  builds unchanged.
- With all packages read, gosec reported 3 low (G104) and golangci-lint 12 (errcheck). They were fixed
  in the next run, above.

## 2026-12-18 — 1.1.1797576296

| Check | Result |
|---|---|
| run | complete |
| not loaded | 3 package(s) could not be loaded on this host and were NOT read by go vet, govulncheck or golangci-lint (see `.secscan/unloadable.txt`) |
| `golint` | 0 finding(s) |
| `go vet` | 4 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 2 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | not read (the server at http://127.0.0.1:8131 did not answer) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

**Incomplete reading, not a clean bill.**
- 3 packages (`cmd/goregress`, `internal/adapters/sshboard`, `internal/core/regress/mocks`) could not
  be loaded, so go vet, govulncheck and golangci-lint did not read them.
- go vet's 4 "findings" were those load failures. gosec's one low was an unchecked `conn.Close()` on a
  dial-failure path.
- The cause and the fixes are in the next entries.
- The race run (2 targets) passed, gitleaks 0, semgrep 0.
