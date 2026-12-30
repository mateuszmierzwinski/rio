# Security posture — relhub

What the scanners found, newest first — one entry per run of
`./gen_security_posture.sh tools/relhub` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.

## 2026-12-30 — 1.1.1798623253

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 0 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 21 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-30T04:23:42-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The third run, on the code as committed: every scanner at zero.

- **Fixed since the entries below** (all in code this project added; none silenced by a configuration):
  golint's 33 and golangci-lint's 33 (the comment form on exported errors; unchecked errors: a write path's
  close error is now returned, `writeAtomically` removes its temporary file on failure, with two new tests; a
  read-side close is discarded explicitly); semgrep's finding (`proxy_set_header Host` in the nginx vhost now
  sends the server's own name) and its scan error (the page templates are whole documents now); the gitleaks
  finding (a test's key-shaped literal is made at run time instead); Binnacle's issue (a header name three
  times: one constant) and hotspot (the test harness's fixed publish token: each test world makes its own).
- **Justified, each on its line:** gosec G101 (the NAME of the environment variable that holds the token), G125
  (a download path built only from a manifest that passed the grammar: no `/`, `..` or `%`), G302 (an
  artifact is public and group-readable for a backup user, as the description beside it), G304 in the test
  harness (its own temporary directory).
- **Not run:** govulncheck could not be refreshed without the network in the fixing pass; this run's own
  line above is the script's. The project has no third-party dependency.

## 2026-12-30 — 1.1.1798622082

| Check | Result |
|---|---|
| run | complete |
| `golint` | 33 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 6 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 1 finding(s), 1 scan error(s), exit 0 |
| `golangci-lint` | 33 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 21 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 1 open issue(s), 1 hotspot(s) to review, quality gate OK (analysis of 2026-12-30T04:07:16-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The second run, after one change: a release is moved into the hub's tree beside its final name and renamed,
never moved between parent directories (minikern's XFS cannot do that; found by running the hub on the board).

- **Same findings as the first run, not yet triaged then:** see the entry above for what became of each.
  Nothing new came with the change.

## 2026-12-30 — 1.1.1798621743

| Check | Result |
|---|---|
| run | complete |
| `golint` | 33 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 6 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 1 finding(s), 1 scan error(s), exit 0 |
| `golangci-lint` | 33 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 21 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 1 open issue(s), 1 hotspot(s) to review, quality gate OK (analysis of 2026-12-30T04:07:16-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The first run of a new project. **All of it is new code, so all of it is owed** (Rule 29.3): golint 33,
golangci-lint 33, gosec 1 high and 6 medium, semgrep 1 finding and 1 scan error, gitleaks 1, Binnacle 1 issue
and 1 hotspot with its gate OK. Read and fixed in the entries above; none adopted.

- **The one high** (gosec G101, "hardcoded credentials") is the name of an environment variable.
- **Before and after:** there is no before. After: zero everywhere, two entries up.
