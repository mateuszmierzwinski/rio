# Security posture — planview

What the scanners found, newest first — one entry per run of
`./gen_security_posture.sh tools/planview` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.

## 2026-12-29 — 1.1.1798598810

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 12 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 3 finding(s), 2 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 1: 0 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 65 open issue(s), 1 hotspot(s) to review, quality gate OK (analysis of 2026-12-29T21:45:43-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

Run for the board (`internal/board`, `add.go`, `board.go`, `board_http.go`, the page and its script), the network
allow-list (`allow.go`) and the deployment bundle.

- **New code: nothing found.** None of gosec's 12 or semgrep's 3 is in a file this work added; they are the same findings,
  in the same files, as the entry of 2026-12-22 (templates written with trusted markup, the cookie without `Secure` on a
  panel that is HTTP by design, files opened by paths that are checked before). They stay backlog as recorded there.
- **golangci-lint 1 → 0**; Binnacle 67 → 65 open, the gate OK. The board's own findings (a script written with `var`,
  cards that were not buttons for a keyboard, a literal repeated) were fixed before this entry's scan.
- **The race line reads "exit 1, 0 passed" and is not a failure of the code**: the scanners ran while the tree was being
  edited and one build in the middle did not compile, so the tests were skipped. Run again by hand on the finished tree:
  7 targets passed under the race detector, no report.
- semgrep's second scan error is its HTML parser meeting Go's template syntax in `web/board.html`, as it does in
  `web/page.html`: the page is covered by the tests that render it (a card's text is escaped, `TestCVEACardsTextIsNotMarkup`).
- What the board adds to the attack surface and how it is held: three POST addresses that write the plan. They take a
  change only where reviews are taken (on this machine, or with a token), only with the process's secret and the
  browser's word that the form came from this page, and only through the locked, validated write
  (`TestCVEAnotherSiteCannotMoveACard`, `TestCVETheBoardIsReadOnlyBeyondThisMachineWithoutAToken`). Served beyond this
  machine it listens on every interface, so `-allow` answers only the networks named
  (`TestCVEOnlyTheAllowedNetworksAreServed`); the token crosses those networks in the clear, which the bundle's README says.

## 2026-12-22 — 1.1.1797955463

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 12 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 3 finding(s), 1 scan error(s), exit 0 |
| `golangci-lint` | 1 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 6 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 67 open issue(s), 1 hotspot(s) to review, quality gate OK (analysis of 2026-12-21T16:19:38-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: the dashboard's section of the desktop's newest screenshots (`internal/adapters/shots`, `shots.go`, the
section of `web/page.html`), and a review page that shows a picture the row does not have yet, with a comment that
attaches it (`openOrUnattached`, the form in `web/review.html`) — Matt's ask, 2026-12-22.

- **golangci-lint 0 → 1, fixed:** staticcheck SA4000 in the new `shots_test.go` (a signature compared with itself, meant
  as "the same pictures give the same signature"): it compares two equal slices now.
- **Binnacle: one new violation, fixed with it,** and a second on new code: `Web:S7930`, the new form's textarea reused the
  decision form's `id="text"` (the two are exclusive branches, which the analyser cannot see), now `first-comment`; and
  `go:S1764`, the same test line as staticcheck's. The gate is re-run after these (next entry or the commit's note).
- **The pictures cannot lead out of the repository:** the finder takes only a directory under `refs/` (no `..`), lists
  plain files only (a symbolic link is not a regular file in its listing) by picture extension, and the page fetches
  them through `/doc`, whose own checks (readable roots, extensions, no link) stand unchanged
  (`TestLinksAndDirectoriesAreNotPictures`, `TestOnlyUnderRefs`). A comment goes through `review-attach`, with its
  CSRF secret, `Origin` and host checks; no new form action was added.
- **gosec 12 medium, semgrep 3: the same as on 2026-12-21** (lines moved), accepted then for the reasons given on
  2026-12-19 (G120, G203, G705, G304, G302, G204, G124; the two template strings and the cookie on loopback).
- **Backlog, unchanged:** Binnacle's 67 in `web/app.js`, `plan.go`, `main.go` and the dashboard's row template.

## 2026-12-21 — 1.1.1797887951

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 12 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 3 finding(s), 1 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 5 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 67 open issue(s), 1 hotspot(s) to review, quality gate OK (analysis of 2026-12-19T18:42:23-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: a check by hand "at the board" (`-request ROW -at-board`, the log's `atboard` event), waiting in a panel
section of its own (Matt, 2026-12-21). Binnacle was re-run after the change: 67 open, gate OK (the line above is the
script's earlier reading).

- **New code: no findings.** None of gosec's, semgrep's or Binnacle's lines fall on what the change added (`opensItem`,
  `AtBoard`, the split `waiting`, the new section of `web/page.html`).
- **gosec 12 medium, the same twelve as on 2026-12-19**, accepted then for the reasons given there (G120, G203, G705,
  G304, G302, G204, G124). Its 4 low findings of then are gone (the unchecked writes fixed in that run).
- **golangci-lint 5 → 0**: fixed in the run of 2026-12-19.
- **Backlog, unchanged:** Binnacle's 67 in `web/app.js`, `plan.go`, `main.go` and the dashboard template (one on
  `web/page.html` line 114, the row template, untouched here).

## 2026-12-19 — 1.1.1797698180

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 12 medium, 4 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 3 finding(s), 1 scan error(s), exit 0 |
| `golangci-lint` | 5 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 5 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 68 open issue(s), 1 hotspot(s) to review, quality gate OK (analysis of 2026-12-19T11:35:27-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

First run of this project, at the change that lets the panel take decisions (reviews). There was no scan before it, so
there is no count to compare with; what is old and what is new was told apart by the lines the change touched.

- **Fixed here:** the five unchecked writes (`golangci-lint`, `gosec` G104), all from before; one repeated literal in the new
  code (Binnacle).
- **Handled, so accepted, in the new code:** G120 (the form's size is capped by `MaxBytesReader` before it is parsed, and
  tested); G203 and semgrep's template finding in `review_http.go` and `internal/markdown` (everything of a document is
  escaped; hostile inputs and a fuzzer check that only this package's tags come out); G705 (a document is served only as
  text, PDF or a picture, with `nosniff`); G304 (`files.go`, `review.go`: the paths are the plan's and the log's, given on the
  command line, and documents go through `os.Root` and no link); G302 (the review log is committed, so readable).
- **Accepted, from before:** G203 in `main.go` (constant SVG), G204 (git, with the plan's own path), G124 (the cookie is
  `Secure` when the request came over TLS; the panel on loopback has none).
- **Backlog, from before, not touched:** Binnacle's 67 issues in `web/app.js` (`var`, `getAttribute`), `plan.go` and `main.go`
  (long functions: `Parse`, `serve`). Its one "bug" is an `<li>` in a template whose list is where it is used.
- **What the tests hold against** (`TestCVE*` in `review_http_test.go`): forged decisions from another site, DNS rebinding,
  reading outside the documents, scripts in documents, oversized forms, and an open port without a token.
