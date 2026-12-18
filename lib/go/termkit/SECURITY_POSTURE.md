# Security posture — termkit

What the scanners found, newest first — one entry per run of
`$MONOREPO/gen_security_posture.sh lib/go/termkit` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.

## 2026-10-07 — 1.0.1791423297

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 2 high, 0 medium, 7 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 9 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 4 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-10-07T18:33:52-0700) |

### Triage

**Baseline — the first run for this library** (Rule 29.6), taken the day its
four packages were promoted out of `experimental/lazurite/internal`
(2026-10-07). The code is Lazurite's, moved without a change of behaviour: one
interface was added (`tty.Port`, what `tty.Open` answers in place of
Lazurite's own port) and import paths were rewritten. Every finding below was
therefore counted in Lazurite's entries until today; nothing here is new code.

- gosec 2 high (G115), both read and accepted:
  - `tty/sys.go:37` `int32(fd)` — a file descriptor, from `os.File.Fd()`,
    put into `pollfd`. Descriptors are small non-negative integers bounded by
    `RLIMIT_NOFILE`; the conversion cannot lose anything.
  - `term/input.go:216` `Mods(nums[1]-1)` — a CSI parameter narrowed to the
    modifier byte. `numbers` bounds each parameter to 0..65535, the caller
    checks `> 0`, and the result is masked with `Shift|Alt|Ctrl` on the same
    line: a truncated high bit can only clear, never set, a modifier.
- gosec 7 low (G103, `unsafe`): the `ioctl` and `ppoll` calls that put the
  terminal in raw mode and read its size. They are the reason the package
  exists; each passes a pointer to a local struct of the kernel's own layout.
- golangci-lint 9: eight unchecked `Close` errors in `tty_test.go`'s pipe
  clean-up and one ineffectual assignment in `edit_test.go`. Test code;
  backlog, as it was in Lazurite.
- Race detector clean, govulncheck 0, semgrep 0, gitleaks 0, Sonar 0 open
  issues and gate OK on the first scan.
