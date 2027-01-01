# Security posture — quokkaos

What the scanners found, newest first — one entry per run of
`$MONOREPO/gen_security_posture.sh userland/quokkaos` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.

## 2027-01-01 — 1.1.1798799140

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 124 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2027-01-01T05:20:59-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

- **What this run covers:** two services changed for hibernation (commit 8205a32): `cmd/wifid` asks the kernel
  what is plugged in before it waits for a notice (`/proc/usbwifi`, a fixed path, its product number parsed as 16
  bits), and `cmd/timesyncd` reads a count from `/proc/hibernate` every five seconds of its wait and sets the
  clock again when it changes. Neither takes anything from outside the machine.
- **New code: zero** from every scanner; 124 targets pass under the race detector (the new wait in `timesyncd`
  starts no goroutine).
- **Older, unchanged:** gosec's 9 medium and 1 low and gitleaks' test fixture, as on 2026-12-30.

## 2026-12-31 — 1.1.1798779327

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 124 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-31T23:16:40-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

- **What this run covers:** the code as it is committed. The third run was started while two functions were
  still being split (`ptp`'s exchange, `adb`'s Shell) and a tool's error words changed after it: this run is of
  the final text.
- **New code: zero** from every scanner; 124 targets pass under the race detector.
- **Older, unchanged:** gosec's 9 medium and 1 low (`internal/adapters/osfs`, `internal/adapters/proc`,
  `cmd/init`, `cmd/qservice`, `cmd/xfscheck`) and gitleaks' test fixture, as on 2026-12-30.
- **Binnacle:** gate OK on the analysis of 23:16, made after the split; the scan made for the commit is named in
  its message.

## 2026-12-31 — 1.1.1798776681

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 124 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-31T21:33:56-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

- **What this run covers:** the second run's findings in the phone tools, fixed (below), and two functions split
  to the 25-line rule (`ptp`'s exchange, `adb`'s Shell); a response is now checked to be its own request's.
- **New code: zero** from every scanner; 124 targets pass under the race detector.
- **Older, unchanged:** gosec's 9 medium and 1 low (`internal/adapters/osfs`, `internal/adapters/proc`, `cmd/init`,
  `cmd/qservice`, `cmd/xfscheck`: the counts of 2026-12-30) and gitleaks' one, a test fixture's made-up key in
  `fssd/internal/proto/s3/harness_test.go` (there since the seed commit).
- **Binnacle:** the line above read an analysis from before this work (21:33). The scan made for the commit is the
  one that counts; its result is in the commit's message.

## 2026-12-31 — 1.1.1798776103

| Check | Result |
|---|---|
| run | complete |
| `golint` | 1 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 6 high, 12 medium, 4 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 18 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 124 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-31T21:33:56-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

- **What this run covers:** the fixes for the first run, and new code: plan K10.4's phone tools (`internal/ptp`,
  `internal/adb`, `internal/fastboot`, `internal/adapters/usbbulk`, `cmd/mtp`, `cmd/adb`).
- **The first run's findings are gone** but one: a `#nosec` that stood after another comment on its line was not
  read (`aicfmac/utils.go`); the reason now leads the comment.
- **New code, fixed for the third run:** 5 high (G115: lengths and one RSA exponent written as 32 bits: each
  bounded, said on its line; the exponent is now checked to be positive and inside 32 bits, a key that is not is
  refused). 3 medium and 3 low in `cmd/mtp` (the files it writes are where its user says, as any file they make:
  said on the line; three closes whose error changes nothing are marked so). 15 errcheck (prints to the tool's
  own output), 2 conditions rewritten without a negated group, one unused field of a test, one constant with no
  comment of its own (golint).
- **Race detector: clean**, 124 targets: the first run's failure was a test's five-second wait, not a race.
- **Older, unchanged:** as in the third run's entry.

## 2026-12-31 — 1.1.1798774829

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 47 high, 13 medium, 5 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 26 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 3: 117 target(s) passed, 1 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-31T21:33:56-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

- **What this run covers:** everything since the run of 2026-12-30: the print service (`cmd/gcupsd`, `cmd/lp`,
  `internal/ipp`, `internal/raster`, `internal/printing`), Wi-Fi's access point and the welcome page
  (`internal/aicfmac`, `internal/wpa`, `cmd/wifid`, `cmd/portald`), Bluetooth mice read by their report map
  (`internal/hidmap`). **This run should have been made with each of those commits and was not**: they went in
  on Binnacle's gate and the tests alone. Nothing below was exploitable as far as was found, and two things were
  wrong.
- **Fixed, real:**
  - `cmd/gcupsd`'s administrator token was kept in a struct for the life of the service (Rule 22.1). It is in its
    file only now (root's, 0600, in a folder that is 0750), read for each request that shows one; a file that
    cannot be read matches nothing (tested).
  - `/etc/rio/printers.conf` was written 0644. A printer's address may carry a name and a password: 0600.
  - `cmd/lp cancel` read a job's number with `Atoi` and cut it to 32 bits (G109): parsed as 32 bits, so a number
    too large is refused where it was wrapped.
  - A job's number, size and time are IPP 32-bit integers: one that does not fit stops at the largest
    (`whole32`) where it wrapped (a job made after 2038 would have said 1901).
  - An IPP name or value longer than 65,535 bytes is cut to that where its length wrapped and the message no
    longer parsed.
  - 21 errcheck findings (closes and removes whose error changes nothing, marked so; prints to the tool's own
    output), 4 conditions rewritten without a negated group, one error value nothing returned, removed.
- **Said on the line, not changed (38 G115, 2 G101, 1 G304, 1 G301):** conversions bounded by what is built
  just above them (lengths of fixed structures, copy counts into fixed room, a colour part shifted to a byte,
  IPP's two's-complement integers), each with its own reason; two constants gosec took for credentials (a
  path, a MIME type); the file `lp` is told to print; `/etc/rio`'s mode.
- **Race detector:** `internal/printing`'s two tests that follow a job failed: they waited five seconds for a job
  that, with the detector on and eight tests beside it, takes longer to turn a page into raster. No race was
  reported. The wait is a minute now.
- **Older, unchanged:** gosec's 9 medium and 1 low and gitleaks' test fixture, as on 2026-12-30.

## 2026-12-30 — 1.1.1798640673

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 107 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 1 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-30T05:01:02-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

- **What this run covers:** `cmd/vncprobe` learned two things to send, for trying the screenshot tool's keys on
  the board: the Print key by name and `Super+Shift+<digit>`. A test tool's script builder; nothing a service runs.
- **New code: zero** from every scanner. The chord takes one digit and refuses anything else (tested).
- **Older, unchanged:** gosec's 9 medium and 1 low and gitleaks' test fixture (`fssd/.../harness_test.go`).
- **Binnacle** showed 1 open issue when this run read it; the scan made after the run reads 0 open (asked
  through its API), gate OK. Which issue it was is not known: it was gone before it was read.

## 2026-12-30 — 1.1.1798624784

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 1 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 107 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-30T04:48:44-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

- **What this run covers:** a paired Bluetooth mouse in use (`cmd/bluetoothd/mouse.go`: encryption from kept keys,
  the HID service readied in the boot protocol, its reports into the desktop's pointer), a paired device taken up
  again by itself (`service.go`), `internal/att`'s Find Information and unanswered writes, `btstate`'s
  `PairedSince`/`MarkConnected`, and `inputarea`'s `Motion`.
- **Fixed:** golangci-lint's one issue, a test helper (`indexOfOp`) left unused when a test was rewritten: removed.
- **New code: zero** from gosec, semgrep, vet, lint, govulncheck and the race detector. Three narrow `#nosec G115`
  in the new code, each with its reason: signed bytes of a mouse report read as signed, and a movement bounded
  on the line before it is narrowed.
- **Attacker's view of the new path:** a device's report moves the pointer only after the link is encrypted with
  keys from pairing or from the bond file (0600); a report shorter than three bytes is dropped; movement is cut to
  4096 pixels and the wheel to 8 notches an event; a device listing characteristics without end is stopped after
  32 asks; a device answering with a handle that goes backwards is refused as malformed.
- **Older, unchanged:** gosec's 9 medium and 1 low and gitleaks' test fixture (`fssd/.../harness_test.go`).
- **Binnacle** was scanned again after this run, with the mouse code's coverage: gate OK (see the commit).

## 2026-12-30 — 1.1.1798623301

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 107 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 1 open issue(s), 0 hotspot(s) to review, quality gate ERROR (analysis of 2026-12-30T04:23:26-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The Bluetooth service's pairing and key store (plan K10.5, P1.8), on the code as committed.

- **New code: no finding** from any scanner in `cmd/bluetoothd` or `internal/{hci,btstate,btbond,smp,l2cap,att,rtlbt}`.
  The race detector's 107 targets include them.
- **This table's Binnacle line is a stale analysis** (04:23, read before this run's own scan was taken in): it
  shows the one issue the entry below explains. Scanned by hand after this run: 0 open issues, gate OK.
- **Older, unchanged:** gosec's 9 medium and 1 low and gitleaks' test fixture (`fssd/.../harness_test.go`).

## 2026-12-30 — 1.1.1798622960

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 107 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 1 open issue(s), 0 hotspot(s) to review, quality gate ERROR (analysis of 2026-12-30T04:23:26-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The same work one step earlier.

- **Found, in new code:** Binnacle's `go:S3776`: `pairingStep` in `cmd/bluetoothd/pair.go` at cognitive
  complexity 16 of 15 allowed. Real: the loop did three things. Split into `whenEncrypted` and `securityUnit`;
  the tests are unchanged and pass. Fixed in the entry above.
- **Older, unchanged:** 9 medium, 1 low, the gitleaks fixture.

## 2026-12-30 — 1.1.1798622217

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 1: 0 target(s) passed, 1 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-30T03:44:20-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

A run taken while the service's running mode was being written (the status file, the command directory, the
device table): a measurement of work in progress, kept because every run is an entry.

- **New code: no finding.** `internal/btstate` came with this run; names from other people's devices are made
  safe before they reach a status line (control characters and new lines cannot forge a line: tested).
- **Older, unchanged:** 9 medium, 1 low, the gitleaks fixture.

## 2026-12-30 — 1.1.1798613708

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 104 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-30T01:50:21-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The third run of the Bluetooth work (plan K10.5), on the code as committed.

- **Fixed since the entry below:** gosec's last high finding, `G115` in `internal/att/utils.go` (a 16-bit unit
  size written as two bytes by conversion): written with `binary.LittleEndian.AppendUint16` now.
- **New code: no finding.** `cmd/bluetoothd` and `internal/{hci,rtlbt,l2cap,att}` have none from any scanner; three
  `#nosec G115` notes in them each name the bound checked on the line above. The race detector's 104 targets
  include the new ones. Binnacle's gate failed once in between on new-code coverage (79.9% against 80): the device
  adapter and the two command-line tasks had no test; they have now (a named pipe stands in for the device).
- **Older, unchanged:** gosec's 9 medium and 1 low and gitleaks' test fixture
  (`fssd/internal/proto/s3/harness_test.go`), as in the entries of 2026-12-26.

## 2026-12-30 — 1.1.1798612848

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 104 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-30T01:24:55-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The second run of the same work, after the connection code was added.

- **Fixed since the entry below:** the three high `G115` findings (see there).
- **Found here, in new code:** one high `G115`, `internal/att/utils.go` line 7. Real in form, harmless in effect
  (both bytes of a 16-bit number were being written); fixed in the next entry rather than excused.
- **This table's Binnacle line is the earlier analysis** (01:24): the scan of this run was read before it was
  taken in. Scanned by hand afterwards: see the entry above.
- **Older, unchanged:** 9 medium, 1 low, and the gitleaks fixture.

## 2026-12-30 — 1.1.1798612193

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 3 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 102 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-30T01:24:55-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The first run with the Bluetooth packages (`internal/hci`, `internal/rtlbt`, `cmd/bluetoothd`).

- **Found in new code: three high `G115`** (integer conversions): `internal/hci/utils.go` line 11, twice (a
  command's opcode and its parameter count written as bytes), and `cmd/bluetoothd/listener.go` line 67 (an
  inquiry's length in the command's units). None could overflow as the code stood (the count is checked against
  255 two lines up, the length is capped at 0x30), but new code is held to zero: the opcode and lengths are
  written with `encoding/binary`, the count carries a `#nosec` that names its check, and the inquiry length is its
  own function with a test for a negative and an hour-long duration.
- **Before and after:** 0 high before this work, 3 here, 0 two entries above. Medium and low unchanged at 9 and 1.
- **Older, unchanged:** the gitleaks fixture.

## 2026-12-26 — 1.1.1798287297

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 99 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 1 open issue(s), 0 hotspot(s) to review, quality gate ERROR (analysis of 2026-12-26T07:07:03-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The second run of the same change, after the one thing the first run's follow-up found was fixed.

- **Fixed since the entry below:** Binnacle's one open issue, `gomod:BN9401` (critical): gin v1.13.0 had come
  out since the last scan. `go.mod` here and in `fssd` name v1.13.0 now (`go mod tidy` moved validator,
  go-json, mimetype, x/arch and protobuf with it and dropped cloudwego/iasm and yaml.v3); the 282 host tests
  pass, the new `statsd` is on the board, and the Go gate passes with it. This table's Binnacle line was read
  before the scan that followed the fix: scanned again by hand afterwards, 0 open issues, gate OK.
- **New code: no finding**, as below. govulncheck finds nothing in the moved modules.
- **Older, unchanged:** gosec's 9 medium and 1 low and gitleaks' test fixture.

## 2026-12-26 — 1.1.1798286810

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 99 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-24T19:40:10-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change measured: `cmd/vncprobe` got `-keylatency` (`latency.go`: a key sent through the server, the
framebuffer device read until its rows change), for timing a key to the pixel on the board.

- **New code: no finding.** `cmd/vncprobe/latency.go`, `main.go` and their tests appear in no scanner's report.
  Two lines carry a `#nosec` with its reason: G304 on the framebuffer device the operator names, G115 on a
  letter's keysym. The race detector is clean over 99 targets.
- **Older, unchanged:** gosec's 9 medium and 1 low and gitleaks' test fixture, the same counts as the entries
  below.
- The table's Binnacle line names an analysis of 2026-12-24: the script read the last analysis it found. Scanned
  by hand after this run, the gate was **not** OK: one new issue, not in this change's code (`gomod:BN9401`, a
  newer gin). It is fixed in the entry above.

## 2026-12-25 — 1.1.1798252729

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 99 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-24T19:40:10-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change measured: `cmd/vncprobe` learnt one more chord, Control+Shift+<letter> (`controlChord` in
`script.go`), to press a terminal's paste on the board.

- **New code: no finding.** `cmd/vncprobe/script.go` and its test appear in no scanner's report beyond what
  was there (the one `#nosec G115` on printable ASCII, from before, a few lines away). The race detector is
  clean over 99 targets.
- **Older, unchanged:** gosec's 9 medium and 1 low and gitleaks' test fixture, the same counts as the entry
  below.

## 2026-12-24 — 1.1.1798159210

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 99 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-24T12:32:28-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The second run of the same change, after the first one's findings were fixed.

- **Fixed since the entry below:** gosec's two high (G115 in `internal/stats/sysinfo.go`: a 32-bit field read as
  signed by a narrowing conversion; it is `signed()` now, which converts nothing down and is tested at both ends)
  and golangci-lint's three (`errcheck`: the closes in `internal/adapters/sysarea`).
- **New code: no finding.** `internal/stats/{sysinfo,area_collector,errors}.go`, `internal/adapters/sysarea` and
  `cmd/statsd/main.go` appear in no report. Two lines carry a `#nosec` with its reason: G304 on the device path
  the composition root gives, and G103 on the one aligned word of the mapping that is read atomically (the
  kernel's change counter: read byte by byte it could mix two values). The race detector is clean over 99 targets.
- **Older, unchanged:** gosec's 9 medium and 1 low and gitleaks' test fixture, as in the entries before.

## 2026-12-24 — 1.1.1798159039

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 2 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 3 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 99 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-24T12:32:28-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change in this project: statsd takes its snapshots from the kernel's system-information area
(`/dev/system_info`, plan K8.4): `internal/adapters/sysarea` maps it, `internal/stats` decodes it
(`sysinfo.go`, `area_collector.go`), and `cmd/statsd` uses it when the kernel has it and `/proc` when not.

- **Real, in the new code, fixed in the run above:** gosec's 2 high (G115, `int32(uint32)` in `sysinfo.go` for the
  niceness and the temperature) and golangci-lint's 3 (`errcheck` on `Close` in `sysarea.go` and its test).
- **Older, unchanged:** gosec's 9 medium and 1 low, gitleaks' test fixture.

## 2026-12-24 — 1.1.1798133246

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-23T23:37:19-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change in this project: `internal/stats` reads `MemAvailable`, `Cached` and `Dirty` from `/proc/meminfo`
(the kernel's filesystem cache, K5.1), `top` prints them on its memory line, and statsd's page shows them.

- **New code: no finding.** The three changed files (`internal/stats/{models,utils}.go`, `cmd/top/output.go`)
  appear in no scanner's report. The race detector is clean over 98 targets.
- **Older, unchanged:** gosec's 9 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`); gitleaks'
  test fixture (`fssd/internal/proto/s3/harness_test.go`, a fake S3 key). The same counts as the entry before.

## 2026-12-23 — 1.1.1798075616

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-22T05:37:31-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change in this project: `test/e2e`'s `TestTheBoardBootsOnScripts` pins the rootfs with the new `soundd`
service (default runlevel, after `areas`; nine programs run by a boot). No program of this project changed.

- **New code: no finding** (test code only). The race detector is clean over 98 targets.
- **Older, unchanged:** gosec's 9 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`); gitleaks'
  test fixture (`fssd/internal/proto/s3/harness_test.go`, a fake S3 key).

## 2026-12-23 — 1.1.1798072494

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-22T05:37:31-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The run for the commit: `vncprobe -move x,y` (the pointer put somewhere with no button down), to see what the
desktop shows under the pointer on the board (the Menu's rows and power icons). Nothing else in this project
changed since the entry below.

- **New code: no finding.** gosec, semgrep, golangci-lint, golint and vet raise nothing in `cmd/vncprobe`; the race
  detector is clean over 98 targets.
- **Older, unchanged:** gosec's 9 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`); gitleaks'
  test fixture (`fssd/internal/proto/s3/harness_test.go`, a fake S3 key).

## 2026-12-23 — 1.1.1798071286

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-22T05:37:31-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

A run made while the Menu's power icons were still being changed on Matt's word (the check run it belonged to
was stopped and started again three times for his changes); the tree of this project was the same as in the
entry above, with `vncprobe -move` in it. Same result: no finding in new code, the older 9 medium and 1 low of
gosec and gitleaks' test fixture unchanged.

## 2026-12-23 — 1.1.1798065742

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-22T05:37:31-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: `vncprobe -key` gained `Up`, `Down`, `Page_Up`, `Page_Down` and `Super+<name>` (the chords are a
table of held keys now, Alt and Super), to press the desktop's maximize and minimize keys on the board.

- **New code: no finding.** gosec, semgrep, golangci-lint, golint and vet raise nothing in `cmd/vncprobe`; the race
  detector is clean over 98 targets.
- **Older, unchanged:** gosec's 9 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`); gitleaks'
  test fixture (`fssd/internal/proto/s3/harness_test.go`, a fake S3 key).

## 2026-12-23 — 1.1.1798062655

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-22T05:37:31-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: `reboot` tells the desktop before it restarts or powers off (`cmd/reboot/farewell.go`: the action
written to `/run/rio-leaving`, then 1.5 s for displayd to show "Restarting" or "Shutting down", and neither when no
display server runs); `vncprobe -key` gained `F4`, `Super` and `Alt+<name>`, to press Alt+F4 and the Windows key
on the board.

- **New code: no finding.** gosec's one candidate, the 0644 file `reboot` writes, is annotated in place: displayd
  reads it, and it holds one word that is no secret. semgrep, golangci-lint, golint and vet raise nothing in
  `cmd/reboot` or `cmd/vncprobe`; the race detector is clean over 98 targets.
- **Older, unchanged:** gosec's 9 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`); gitleaks'
  test fixture (`fssd/internal/proto/s3/harness_test.go`, a fake S3 key).

## 2026-12-23 — 1.1.1798058198

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-22T05:37:31-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The run after the fix named in the entry below: `test/e2e`'s `TestTheBoardBootsOnScripts` pins the rootfs as it
is (the `displayd` service, `timesyncd` in the default runlevel, eight programs run by a boot).

- **What changed since the entry below:** the race line, from 1 failed target to 98 passed, 0 failed, 0 data race
  reports. Nothing else moved.
- **New code: no finding** (`cmd/vncprobe`, `internal/coreutils/fileinfo`, `test/e2e`).
- **Older, unchanged:** gosec's 9 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`); gitleaks'
  test fixture (`fssd/internal/proto/s3/harness_test.go`, a fake S3 key).

## 2026-12-23 — 1.1.1798055353

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 3: 97 target(s) passed, 1 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-22T05:37:31-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: `df` no longer lists minikern's virtual file systems (`synthfs`: `/proc`, `/sys`, `/dev`; it printed
"df: /proc: Operation not supported" and exited 1), and `vncprobe` gained `-double` (a double click) and
`-wheel x,y,n` (wheel notches, bounded to 100), to click through the desktop's programs on the board.

- **The race line's one failed target is not a race: it is a wrong expectation, and it is fixed.**
  `test/e2e:e2e_test` (`TestTheBoardBootsOnScripts`) pins the board's services, start order and command lines, and
  the commit before this one (68d5715) added the `areas`-dependent `displayd` service and moved `timesyncd` to the
  default runlevel without updating it. That commit was made after running only the kernel's and the UI's tests:
  the mistake is that the whole tree was not run. The test now pins what the rootfs has; 0 data race reports.
  The next entry is the run after the fix.
- **New code: no finding.** gosec, semgrep, golangci-lint, golint and vet raise nothing in `cmd/vncprobe` or
  `internal/coreutils/fileinfo`.
- **Older, unchanged:** gosec's 9 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`), as in the
  last entry; gitleaks' test fixture (`fssd/internal/proto/s3/harness_test.go`, a fake S3 key).

## 2026-12-22 — 1.1.1797935808

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-22T03:38:59-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: `vncprobe -key Control+<a-z>` (Control_L down, the letter pressed and released, Control_L up; anything
else refused), to prove copy and paste between Wayland programs on the board (displayd's selection offers).

- **New code: no finding.** gosec, semgrep, golangci-lint, golint and vet raise nothing in `cmd/vncprobe`; the
  race detector is clean over 98 targets. Binnacle after the run (fresh coverage): gate OK, 0 open issues (the
  table's Binnacle line is the run before it).
- **Older, unchanged:** gosec's 9 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`), as in the
  last entry; gitleaks' test fixture (`fssd/internal/proto/s3/harness_test.go`, a fake S3 key).

## 2026-12-22 — 1.1.1797928694

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-22T01:32:56-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: `vncprobe -key` (Escape, Return, BackSpace, Tab, by name from a fixed table; anything else refused),
to prove a Wayland client takes input on the board (E4.8); typing split into `typedEvents`, `keyEvents`, `press`.

- **New code: no finding.** gosec, semgrep, golangci-lint, golint and vet raise nothing in `cmd/vncprobe`; the
  race detector is clean over 98 targets. Binnacle after the run (fresh coverage): gate OK, 0 open issues (the
  table's Binnacle line is the run before it).
- **Older, unchanged:** gosec's 9 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`), as in the
  last entry; gitleaks' test fixture (`fssd/internal/proto/s3/harness_test.go`, a fake S3 key).

## 2026-12-22 — 1.1.1797921048

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-21T04:04:50-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: `areactl` loads the ports of plan X1.3 (`port <name> owner=… send=…`): `memberRole` knows the four
roles (rw=, ro=, owner=, send=), members of both kinds are measured as installed, and `entryKind` takes `port`.

- **New code: no finding.** gosec, semgrep, golangci-lint, golint and vet raise nothing in `internal/areas`; the race
  detector is clean over 98 targets.
- **Fixed after the run:** Binnacle's gate failed on one issue, go:S1186 in `cmd/vncd/main.go` (an empty closer for
  view-only mode, from E4.4): it now says why it is empty. The Binnacle line in the table above is from the day
  before; the scan after the fix is OK with 0 open issues, new coverage 80.2%.
- **Older, unchanged:** gosec's 9 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`), one fewer medium
  than the last entry; gitleaks' test fixture (`fssd/internal/proto/s3/harness_test.go`, a fake S3 key).

## 2026-12-21 — 1.1.1797896176

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 2 high, 10 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 98 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-21T04:04:50-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: vncd's input (plan E4.4): `rfb.InputSink` and `NewInteractiveServer`, the key and pointer handlers, the
`inputarea` adapter (displayd's input ring in a named area), `rfb.Interact` and `vncprobe -click/-drag/-type`.

- **Fixed after the run, in the new code:**
  - gosec G115 (2, high) in `vncprobe/script.go`: a typed rune converted to a keysym unchecked. `-type` now takes
    printable ASCII only (its keysyms are the characters there), refuses the rest (`errType`, tested), and the
    conversion after the check carries its reason.
  - gosec G304 in `inputarea.go`: the area's path is its device, a constant or vncd's flag; `#nosec` with that reason.
  - Already in before the run: `clamp16` for pointer coordinates (a test caught `wire16` wrapping -5 to 65531).
- **Accepted, in the new code:** `inputarea`'s `unsafe` word access (G103 was not raised: annotated) for atomics on a
  counter in memory shared with displayd, 4-aligned and in bounds.
- **Security of the change itself:** input reaches displayd only from a logged-in viewer and only with `-input`; view
  only stays the default (`NewServer`), as the rfb tests assert; the ring drops events rather than block a session.
- **Older, unchanged:** gosec's other 10 medium and 1 low (`osfs`, `proc`, `xfscheck`, `init`, `qservice`), gitleaks'
  test fixture. Race detector clean over 98 targets.

## 2026-12-21 — 1.1.1797892627

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 3: 95 target(s) passed, 1 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-21T04:04:50-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: `areactl` (plan X1.4), its core `internal/areas` and adapters `internal/adapters/areafiles`, and the
`areas` service in the board's `/etc`.

- **The race detector's one failure was a real regression of this change, not a race**: `test/e2e`'s
  TestTheBoardBootsOnScripts lists the board's scripts, their runlevels and the commands they run, and the new `areas`
  script was in none of its expectations. Fixed after the run: `areas` goes in `boot` (`etc/levels`, so the policy is
  loaded before any service maps a name), it calls `areactl` by name through `PATH` as the other scripts call theirs,
  and the test expects it (`scriptOf` names the script a one-shot program ran for). The whole suite then: 96/96 pass.
- **New code: no findings** from golint, vet, gosec, semgrep, golangci-lint or Binnacle. `areafiles`' two file opens
  carry their reasoned `#nosec` (the configuration directory's own files; a program root's configuration names).
- **gosec 9 medium, 1 low; gitleaks 1**: the same older findings as the entry before (`osfs`, `proc`, `xfscheck`,
  `init`, `qservice`; the s3 test fixture), unchanged.

## 2026-12-21 — 1.1.1797891815

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 94 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-21T04:04:50-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The change: `vncprobe -save` (plan E4.3), so the desktop can be seen through vncd from afar. `rfb.Capture` keeps the
full update, and `placeRect` puts each rectangle into the Frame, **refusing one that reaches past the screen or is short
of bytes**, so a hostile server cannot make the client write out of bounds (tested). The new `pngshot` adapter writes
the PNG, never over an existing file.

- **New code: no findings.** None of gosec's, semgrep's, golangci-lint's or Binnacle's lines fall in `internal/rfb` or
  `internal/adapters/pngshot`. pngshot's one file creation carries its reasoned `#nosec` (a screenshot at the path the
  user named).
- **gosec 10 → 9 medium, 1 low**: the same rules in the same older files as the last entry (`osfs`, `proc`, `xfscheck`,
  `init`, `qservice`), accepted there; one fewer, from work in between.
- **gitleaks, 1 in the working tree**: `fssd/internal/proto/s3/harness_test.go:34`, a test fixture's made-up secret
  (`aliceSecret`), the same one the last entry counted. Not a secret; backlog: an allow-list entry for test fixtures.
- Binnacle 0 open, race detector clean over 94 targets.

## 2026-12-21 — 1.1.1797843698

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 10 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 93 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-20T02:03:10-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

What this run measured: the new `cmd/hibernate` (plan S1.7), a root-only command that syncs and hibernates through
`/sys/power`.

- **Fixed:** gosec G304 (medium) in `cmd/hibernate/hibernate.go:71`, `os.OpenFile(path)` in `WriteFile`. The path is
  always one of the command's three fixed kernel paths (`/sys/power/state`, `/sys/power/disk`, `/proc/hibernate`), never
  input. It is annotated, as `ReadFile` beside it already was. This is the one medium more than the entry before (9 to 10);
  after the annotation the new code adds none.
- **Accepted, unchanged from before:** the other 9 gosec mediums and 1 low, and gitleaks' one finding in the working tree
  (`generic-api-key` in `fssd/internal/proto/s3/harness_test.go:34`, a test fixture's fake key). This change did not
  touch them; they are counted as before.
- Binnacle: the line above is the analysis of 2026-12-20, read before this change was scanned. Scanned afterwards
  (`gen_coverage.sh`, then `gen_binnacle.sh userland/quokkaos`): quality gate OK, 0 open issues.
- golint, go vet, govulncheck (0 called), semgrep, golangci-lint: 0. Race detector: 93 targets, no race.

## 2026-12-20 — 1.1.1797750097

| Check | Result |
|---|---|
| run | complete |
| `golint` | 0 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 0 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 0 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 92 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-18T11:10:18-0500) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The run: the shell's `( cmd & )` fix (a subshell's background jobs ended with it). The change adds no finding.

- **Accepted, as on 2026-12-18 and unchanged:** gosec's 10 (init, shell and service manager running programs and
  touching service directories) and gitleaks' 1 (AWS's documentation key in `fssd`'s test).
- **Gone since then:** gosec's one high (G115 in xfscheck, annotated that day), golint's 4 and golangci-lint's 6.
- **Binnacle**, scanned again after this entry was made: gate OK.

## 2026-12-18 — 1.1.1797608079

| Check | Result |
|---|---|
| run | complete |
| `golint` | 4 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 6 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 92 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| Binnacle (the gate, `gen_binnacle.sh`) | not read (the server at http://127.0.0.1:8131 did not answer) |
| SonarQube (optional) | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

The run: owed under Rule 29.6 since the x/crypto bump, and the first under RIO's key. Measured before the
fixes below; the counts are lower than 2026-12-15's (13 high, 29 golangci) because that backlog was worked
down in the monorepo before the copy.

- **Binnacle** read "did not answer": the server was up, but had never analysed `rio.userland.quokkaos`.
  `gen_security_posture.sh` now tells the two apart. First scan: gate OK, 1 vulnerability, 22 smells,
  12 hotspots, 91.4 % coverage.
- **Fixed:**
  - gin v1.10.0 → v1.12.0 (BN9401), and then quic-go v0.59.0 → v0.66.0, which gin 1.11+ pulls in and
    which GO-2026-5676 affects (BN9403; govulncheck found no call path, Binnacle rightly blocks on the
    module). `statsd`, the one board program linking gin, was redeployed and the Go gate passed 39/39
    after a power cycle (`docs/gpu/evidence/2026-12-18-goregress-statsd-gin112-quic066.json`).
  - 14 test rules listed their sources by glob (BN9001); now explicit. The test actions came back cached,
    which proves each list equals what the glob produced. 4 unsorted lists sorted (BN9002).
  - `control.Encode`/`EncodeResponse` share `writeLine` (S4144); sysinfo's digit set is the constant
    `decimalDigits` (S1192); `sed`'s `skipLine` has no empty loop body (S108).
  - golint: 4 constant comments in the expected form. golangci-lint: 5 unchecked writes made explicit
    (tabwriter buffers; xfscheck's verdict travels in its exit status), and the unused
    `(*Supervisor).fileOf` removed.
  - gosec G115 in xfscheck's `decodeReport`: annotated. The kernel writes a signed rc as two's complement,
    and the conversion reinterprets it.
- **Accepted:**
  - gosec G204/G301/G302/G304/G306/G103 (10). These are init, the shell, the service manager and xfscheck
    doing their jobs: argv-form exec of programs the OS runs, `/run` and service directories, paths the
    operator gives. Unchanged since the 2026-12-15 triage.
  - BN9402: modern-go/concurrent's pseudo-version, transitive through gin → json-iterator; it has no
    release to move to. Marked won't-fix in Binnacle with that reason.
  - 12 hotspots marked safe in Binnacle, each with its reason: argv-form exec (9), md5sum/sha1sum (2),
    and shuf's PCG seeded from crypto/rand (1).
  - gitleaks (1, tree): `fssd/internal/proto/s3/harness_test.go:34`, AWS's documentation key, pinned in
    the root `.gitleaksignore`.
- **After:** Binnacle gate OK, 0 open issues, 0 hotspots to review.

## 2026-12-15 — 1.0.1797381659

| Check | Result |
|---|---|
| run | complete |
| `golint` | 13 finding(s) |
| `go vet` | 1 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 13 high, 9 medium, 3 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 1 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 29 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 92 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-15T18:09:34-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

The feature: the classic commands as `/bin/coreutils` (`cmd/coreutils`; packages `internal/coreutils/{lines,
fields,codec,fileinfo,fileops,sysinfo}`, `internal/grep`, `internal/sed`), their shared base (`internal/coreutils`,
`coretest`, `internal/getopt`, `internal/posixre`, `internal/printfmt`, `internal/strftime`), the real adapter
(`internal/adapters/coreos`), the shell's fallback built-ins, and `hostname` (kernel `sethostname`).

- **Fixed, new code** (verified after this run by `go vet ./...` clean, golangci-lint back to the 6 below,
  gosec back to the 11 in the files below):
  - two real bugs: sed went on reading after a read error and returned 2 where GNU sed 4.9 stops with 4
    (`internal/sed/input.go`, `exec.go`; tests added), and the test file system's `Write` could write into the
    caller's buffer (SA1023);
  - gosec G115 (11): bounds checked one by one; each conversion is bounded where it stands and annotated with
    the bound, or no longer converts (`unexpand`);
  - gosec G101 in `fileinfo/pwd.go`: a false positive ("pwd" is the command), annotated;
  - gosec G104 / errcheck: sed's unchecked flush and failure (the bug above); errcheck in tests (13): checked or
    discarded explicitly in benchmarks;
  - semgrep `math-random-used` (shuf): the PCG is now seeded from `crypto/rand`, annotated;
  - golint (9): doc comments on the test fake's exported methods; go vet (1): `t.Error` with `%x`;
  - unused (2), ineffassign (1), staticcheck QF (3): removed or rewritten.
- **SonarQube**: the first scan of this code (19:48) raised 9 (S1192 repeated literals ×5, S1186 empty
  functions ×2, S3776 one long test, S108 an empty loop); fixed, and the rescan at 19:51 shows 0 issues,
  0 hotspots, gate OK, new-code coverage 89.6% (the table's SonarQube line is the earlier analysis).
- **Race detector**: 92 targets, 0 races, in this run.
- **Accepted, unchanged backlog:** golint 4, golangci-lint 6, gosec 1 high, 9 medium and 1 low, gitleaks 1, all
  as in the previous entries and in code this feature did not touch.
- Binnacle was not read: it is kept off until the operator turns it back on.

## 2026-12-15 — 1.0.1797376008

| Check | Result |
|---|---|
| run | complete |
| `golint` | 4 finding(s) |
| `go vet` | 3 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 7 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 76 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-15T14:49:31-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

The feature: NTP during boot (timesyncd in the `boot` runlevel, ready once the clock is set or after
`-boot-wait`; init keeps `sysinit`/`boot` services on a level change), `date` in the shell, and the
network tools' gaps: `ping` prints `ttl=` and pings IPv6 (`-4`/`-6`, link-local with a zone), `netstat -p`
names each socket's process, and `ifconfig`/`route` change the address and routes through netlink
(`netinfo/request.go`, `adapters/netos/change.go`, `owners.go`). Kernel side in `riscv_minikern`.

- **Fixed, new code:** `go vet`'s three findings (unkeyed `netinfo.Process` literals in
  `adapters/netos/owners_test.go`; also golangci-lint's one new issue, the same finding) — `go vet ./...`
  re-run clean, golangci-lint back to the 6 below. SonarQube's one new finding (S1192, `"%w: %q"` five
  times in `nettools/utils.go`) became `badValue`; the rescan at 18:09 shows 0 issues, 0 hotspots, gate
  OK, new-code coverage 83.1% (the table's SonarQube line is the earlier analysis the script read).
- **On the board** (cross-built `netos_board_test`, root, `NETOS_CHANGE=1`): a route added, read back,
  refused twice (EEXIST), deleted, refused again (ESRCH); IPv4 ping with a TTL; `netstat -p`'s owner of
  this process's own listener. On the host the same tests run against Linux, including IPv6 ping to
  `::1` and EPERM for a change without CAP_NET_ADMIN. The kernel's netlink change parser has its own
  hostile-length cases in `riscv_minikern`'s `:cve` (`netlink_change_test`).
- **gosec:** the new code carries `#nosec G115` on byte-sized netlink fields and interface indexes,
  `G304` on `/proc/<pid>` reads built from a pid, `G306` on timesyncd's empty readiness file and
  `G103` on a test's control-message builder; nothing new is unannotated (counts unchanged).
- **Accepted, unchanged backlog:** golint 4, golangci-lint 6, gosec 1 high, 9 medium and 1 low, and
  gitleaks 1, all as in the previous entry and in code this feature did not touch.
- Binnacle was not read: it is kept off until the operator turns it back on.

## 2026-12-15 — 1.0.1797363913

| Check | Result |
|---|---|
| run | complete |
| `golint` | 4 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 8 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 76 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-15T14:14:46-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

The feature: the network tools, `ifconfig route netstat arp ping` as one binary (`cmd/nettools`,
`internal/nettools`), their parsers (`internal/netinfo`) and their adapter over the kernel
(`internal/adapters/netos`: netlink, `/proc/net`, ping sockets).

- **Fixed, new code:** golangci-lint's two new issues (ST1005, a capitalised error in a test fake, and an
  unused `errNotIPv4` in `nettools`). SonarQube's one new finding (S1192, the same error wrapping five times
  in `netinfo`) became `quoted`. The rescan at 14:49 shows 0 issues, 0 hotspots, gate OK (the table's
  SonarQube line is the earlier analysis the script read).
- **Found by the new CVE tests and fixed in the kernel** (`internal/adapters/netos/cve_test.go`, run on the
  host against Linux and, cross-built as `netos_board_test`, on the board against minikern: 12/12 on
  both):
  - `SO_RCVTIMEO` read the LP64 `struct timeval` as two 32-bit fields, so every timeout under a second
    became "wait for ever", and `ping` to a silent host hung.
  - `getsockname` on a netlink socket answered a `sockaddr_in`, so Go's `NetlinkRIB` failed every dump
    with EINVAL, and so did `net.Interfaces()`.
  - Also covered, already refused: a forged ICMP type, broadcast, an oversized request, and one socket
    reading another's replies.
- **gosec:** the new code carries `#nosec G103` on the three netlink struct casts (length checked before)
  and `G304` on the `/proc/net` read (one of four fixed names, an allow-list tested in
  `TestSystemReadsOnlyTheFourTables`).
- **Accepted, unchanged backlog:** golint 4, golangci-lint 6, gosec 1 high, 9 medium and 1 low, and
  gitleaks 1, all as in the previous entry and in code this feature did not touch.
- Binnacle was not read: it is kept off until the operator turns it back on.

## 2026-12-15 — 1.0.1797361818

| Check | Result |
|---|---|
| run | complete |
| `golint` | 4 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 7 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 73 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-15T12:39:18-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

The feature: `head`/`tail` (with `-f`) and `clear` as shell built-ins, `less` and `more` (`cmd/less`,
`internal/pager`), and the raw terminal and text layout nanog had, moved into `internal/adapters/rawterm`
and `internal/termtext` for all three.

- **Fixed, found by the new CVE tests (`internal/pager/cve_test.go`):** C1 control characters
  (U+0080..U+009F) reached the terminal raw. U+009B is an 8-bit CSI that some terminals act on even in
  UTF-8 mode, so a file paged in `less`, or opened in nanog, could move the cursor or erase the screen.
  `termtext` now draws them as `<U+009B>`, as GNU less does. The same tests cover terminal escapes
  (OSC 8 links as in less CVE-2022-46663, OSC 52 clipboard writes, titles, DCS, report requests), file
  names (the LESSOPEN/LESSCLOSE class of CVE-2024-32487 and CVE-2022-48624, which cannot apply because
  nothing here runs a shell), a pathological search pattern (Go's linear-time regexp), and a huge line
  (held in 64 KiB pieces).
- **Fixed, found on the board:** a zero-length write to a pipe returned EAGAIN in the kernel. `head` at
  the end of its input wrote an empty slice and failed with "resource temporarily unavailable". Both
  sides are fixed: the kernel's `write` returns 0 for zero bytes, as Linux does, and `writeSome` never
  writes nothing. A write error is now reported as one, rather than blamed on the input file.
- **Fixed, new code:** golangci-lint's one new issue (S1009 in `textutils_test.go`). SonarQube's two
  duplicated-literal findings (`cmd/less/run.go`, `internal/shell/textargs.go`) became `report` and
  `optionError`. A rescan at 14:15 shows 0 issues, 0 hotspots, gate OK (the table's SonarQube line is
  the earlier analysis the script read).
- **Accepted, unchanged backlog:** golint 4, golangci-lint 6 apart from the one above, gosec 1 high,
  9 medium and 1 low, and gitleaks 1. These are the previous entry's counts, in code this feature did
  not touch, and the triage given there stands. The new file reads (`os.Open` of a path the user typed
  in `head`, `tail`, `less`) carry `#nosec G304` with that reason.
- Binnacle was not read: it is kept off until the operator turns it back on.

## 2026-12-15 — 1.0.1797356296

| Check | Result |
|---|---|
| run | complete |
| `golint` | 4 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 6 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 69 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-15T12:17:01-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

Run after adding the editor (`internal/nanog`, `cmd/nanog`; `/bin/nano` links to it). **No finding in the
new code** in any scanner: golint 4 and golangci-lint 6 are the earlier entry's counts after its fixes (the
backlog in `internal/ready`, `internal/supervise`, `cmd/rc`, `cmd/xfscheck`, `internal/initd`); gosec's
1 high / 9 medium / 1 low are the same backlog, none in nanog, whose file reads and writes are justified
inline (`#nosec G304` the file the user asked to edit; `G306` an existing file keeps its mode, a new one is
0644 as nano makes it). Race detector: 69 targets, the new one included, no reports. SonarQube scanned again
with nanog (`gen_coverage.sh`, `sonar-scanner`, read back): 0 open issues, 0 hotspots, gate OK. Binnacle is
stopped on purpose.

## 2026-12-15 — 1.0.1797351118

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 8 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 68 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-14T11:48:42-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

Run after the console work (TAB completion and line editing, `cmd/top`, the `uptime` built-in, sshd
pseudo-terminals). Compared with the entry before it:

- **New code, fixed after this run (3):** golint and staticcheck ST1008 on `lineedit/editor_test.go`
  (`typeLine` returned the error in the middle — it is last now), and staticcheck QF1012 in
  `internal/stats/utils.go` (`WriteString(fmt.Sprintf(…))` → `fmt.Fprintf`). The lineedit and stats tests
  pass after both. That leaves golint at 4 and golangci-lint at 6, the earlier counts.
- **gosec:** unchanged, 1 high, 9 medium, 1 low, none in code this work added or changed (the backlog
  in `cmd/xfscheck`, `internal/adapters/osfs`, `internal/adapters/proc`, `cmd/init`, `cmd/qservice`, as
  triaged before). The new code's integer conversions and the sshd shell command are justified inline
  (`#nosec G115`, `G204`).
- **Race detector:** 68 targets, no reports — the two new ones are `cmd/top` and `internal/shell/lineedit`.
- **gitleaks:** the same single, earlier-triaged finding.
- **Binnacle:** not read; the server on the board is stopped on purpose (it stays off until the operator
  says otherwise). SonarQube's figures in the table are from the 2026-12-14 analysis; scanned again after
  the fixes above (`gen_coverage.sh`, `sonar-scanner`, read back through the API): **0 open issues, 0
  hotspots to review, quality gate OK**.

## 2026-12-15 — 1.0.1797342108

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 6 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 66 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-14T11:48:42-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

The work measured: init runs OpenRC scripts only (the TOML loader, `service.Parse`, `runlevel`'s TOML
mode, `cmd/init/spec.go` and `exec.go` removed), init empties `/run` as PID 1 (`osfs.EmptyDir`, refusing
`/`, empty and relative paths; only when PID 1), `supervise-daemon` re-executes itself without
`/proc/self/exe` (`selfPath`). **New code: 0 findings** in every scanner.

Counts against the previous entry (2026-12-14): golint 5 → 5, gosec 1/9/1 → 1/9/1, golangci-lint
7 → 6, semgrep 0, govulncheck 0, race 65 → 66 targets clean, gitleaks 1/1 unchanged. The gosec
`osfs.go` lines moved because `EmptyDir` was added above the existing writers; the findings are the same
pre-existing G301/G302/G304 on `WriteFile` and `Logs` (world-readable state and log directories, paths
from the admin's own config). One golint finding was in a file this work edited (`runlevel.go`, the
`Order` comment) and is fixed after the run, so the next entry should read 4. The rest predate the work
and stay backlog: golint on `ready`/`supervise` const comments, errcheck in `cmd/rc/ask.go` and
`cmd/xfscheck`, the unused `initd.fileOf`, gosec G115 in `xfscheck/report.go`, the gitleaks fixture
(reviewed in earlier entries). **Binnacle not read**: the server is stopped on the operator's
instruction while kernel and filesystem fixes are in progress; SonarQube's result is the 2026-12-14
analysis.

## 2026-12-15 — 1.0.1797341764

| Check | Result |
|---|---|
| run | **INCOMPLETE** — ended during: loadable packages. Checks marked "not run" did not run; this entry is not a clean posture. |
| `golint` | not run finding(s) |
| `go vet` | not run finding(s) |
| `govulncheck` | not run called by this code; not run more in required modules, not called |
| `gosec` | not run high, not run medium, not run low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | not run finding(s), not run scan error(s), exit not run |
| `golangci-lint` | not run issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit not run: not run target(s) passed, not run failed, not run data race report(s) |
| `gitleaks` | not run in the working tree, not run in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-14T11:48:42-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

Stopped before any scanner: the host's `go` (1.26.11) is older than `go.work` requires (1.27). Rerun
immediately with Bazel's Go SDK first on `PATH`, as the script advises — the entry above.

## 2026-12-14 — 1.0.1797267181

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 7 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 65 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-14T11:48:42-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

Measured after O2–O6 of the OpenRC port (TASK.md): `internal/openrc` (openrc-run), `internal/daemon`,
`internal/deptree`, `internal/boot`, `internal/rctools`, the adapters `rcstate`, `rclinks`, `daemonos`, the
binaries `openrc-run`, `start-stop-daemon`, `supervise-daemon`, `rc-service`, `rc-update`, `rc-status`, `openrc`,
init's script mode and the e2e test. **Everything added or changed has zero findings in every scanner and
SonarQube's gate is OK with 0 open issues.** What the entry before this one (same day, a run mid-fix) found in
the new code, and was fixed: Sonar S1186 ×4 (empty bodies without a comment) and S1192 ×4 (duplicated
literals); semgrep's bash parser failing on `prelude.sh` (a `${x:+|}` it could not read; rewritten). Before
either run, golangci-lint/golint/gosec were run on the new packages and their findings fixed (De Morgan ×2,
S1016, three unused declarations, a G702 justified on supervise-daemon re-running itself). The race detector
is clean over 65 targets (boot's parallel levels, supervise-daemon's supervisor and the jobs among them).
Security fixes made on the way, each with a test: `proc.Launcher` ignored `Spec.User`, so a TOML service's
`user =` never dropped privilege (now dropped, supplementary groups cleared, unknown user an error);
`rc disable ../../x` removed whatever the path reached (names and levels checked in `rclinks`). The CVE
cases for the new surface are in `internal/openrc/cve_test.go` (conf.d values never evaluated on a command
line; service and state names cannot traverse; the caller's environment does not reach the service),
`checkpath_test.go` (OpenRC CVE-2018-21269), `adapters/daemonos` (symlinked pidfiles, pid ≤ 1),
`adapters/rcstate`, `adapters/rclinks` and `adapters/proc`. Not new, not adopted, unchanged since the O1
entry: golint 5, golangci-lint 7 (cmd/rc ask errcheck ×2, cmd/xfscheck ×3 — another agent's — and two unused
functions in init/initd), gosec 11 (cmd/xfscheck's HIGH G115, G304 and G103; osfs, proc, init/serve and
qservice modes and paths), the fssd test vector in gitleaks. Over-long bodies that predate this work and are
still over Rule 11 (recorded, not adopted): `cmd/init` `run` (33 lines, 35 before this work),
`proc.(*Reaper).loop` (30), `cmd/init` `runRCOnce` (28), `environmentFor` (26). **Binnacle not scanned**
(`gen_binnacle.sh` uploads to the board, which this work does not touch); its read did not answer. The binnacle
project's own change is `deploy/minikern` (shell and data files, no Go), so no posture run was made for it.


## 2026-12-14 — 1.0.1797266719

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 9 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 1 scan error(s), exit 0 |
| `golangci-lint` | 7 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 65 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 8 open issue(s), 0 hotspot(s) to review, quality gate ERROR (analysis of 2026-12-14T11:41:08-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

Measured mid-fix (the O2–O6 code before its SonarQube findings were addressed): 8 new-code Sonar issues and a
semgrep scan error, all fixed before the entry above, which measures the finished code. Kept because every run
is recorded.


## 2026-12-14 — 1.0.1797263946

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 0 more in required modules, not called |
| `gosec` | 1 high, 12 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 1 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 7 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 54 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-14T10:54:31-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

Measured after O1 of the OpenRC port: `internal/shell` rewritten as a POSIX shell, with the new packages
`internal/shell/{syntax,arith,pattern,port}` and `internal/adapters/shellos` (see `docs/shell.md`). **The new
and changed code has zero findings in every scanner**: before this run golangci-lint, golint and gosec were run
on those packages alone and their findings fixed (staticcheck QF1011/QF1012/QF1001/ST1005/S1011, an unused
error, eighteen golint missing-comment findings); SonarQube's three new-code issues (S1192 duplicated format
literal, S1186 empty function) were fixed and the quality gate is OK. The one finding this run attributed to
the shell — semgrep's `detected-etc-shadow` on a passwd-style sample line in the differential corpus
(`internal/shell/testdata/diff/builtins.cases`) — was test data, and the sample was changed rather than
justified (semgrep on the shell paths now reports 0). The race detector is clean over 54 targets (the
shell's in-process pipelines and background jobs included). Not new, not adopted: golint 5 (unchanged),
golangci-lint 7 (4 before: the 3 new are errcheck in `cmd/xfscheck`, code another agent
is writing in parallel, not touched here), gosec 14 (11 before: the HIGH G115, a G304 and the G103 are in
`cmd/xfscheck`, same author), the fssd test vector in gitleaks. govulncheck now reports 0 reachable (2 before:
the toolchain this run used is Go 1.27.5, the upgrade the last entry asked for). **Binnacle was not scanned**:
`gen_binnacle.sh` uploads to the VisionFive 2, and this task was told not to touch the board; the run's read
of Binnacle found it not answering. Also checked outside the script: `FuzzShell` 8 min (3.5 M execs) without a
crasher, the 502-case differential corpus against `bash --posix` 502/502.


## 2026-12-14 — 1.0.1797263694

| Check | Result |
|---|---|
| run | **INCOMPLETE** — ended during: loadable packages. Checks marked "not run" did not run; this entry is not a clean posture. |
| `golint` | not run finding(s) |
| `go vet` | not run finding(s) |
| `govulncheck` | not run called by this code; not run more in required modules, not called |
| `gosec` | not run high, not run medium, not run low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | not run finding(s), not run scan error(s), exit not run |
| `golangci-lint` | not run issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit not run: not run target(s) passed, not run failed, not run data race report(s) |
| `gitleaks` | not run in the working tree, not run in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-12-14T10:54:31-0500) |
| Binnacle (side by side, `gen_binnacle.sh`) | not read (the server at http://192.168.86.20:8131 did not answer) |

### Triage

Stopped at the toolchain check: the Go on PATH was 1.26 and the monorepo's go.work asks for 1.27. Rerun at
once with Bazel's SDK first on PATH; the entry above is that run. Kept because every run is recorded.


## 2026-12-12 — 1.0.1797091502

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 2 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 11 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 4 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 49 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-03T06:51:02-0500) |

### Triage

Measured after the shell's findings were fixed. The SFTP subsystem (`internal/sftp`, written in-house at the
operator's request: protocol 3 with OpenSSH's posix-rename and fsync, limits on packet size, read size and open
handles), its OS adapter (`adapters/osfs/sftpfs.go`), sshd's subsystem support and the shell's new `ps` and
`kill` have **zero findings in every scanner**; the race detector is clean (49 targets). The shell and sshd
written the day before (2026-12-11) had brought 19 errcheck findings (unchecked writes to the terminal, now
`_, _ =`), one QF1001 and five gosec G301/G302 (mkdir's 0755 and the 0644 of created files and redirects,
the modes any shell uses — justified in `#nosec`); all are resolved here. What remains is the backlog the
2026-11-03 entry describes, unchanged in count: golint 5, golangci-lint 4, gosec 11, the fssd test vector in
gitleaks. govulncheck now reports two reachable standard-library and x/net findings (GO-2026-7052, GO-2026-7038):
they need Go 1.27.5 and x/net 0.64, upgrades that are the operator's call; recorded, not adopted. OpenSSH's
own sftp and scp clients were run against the new server end to end (a 3 MB round trip with matching hashes,
rename over an existing file, chmod, symlink, mkdir and rmdir) before this entry.


## 2026-12-12 — 1.0.1797090036

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 2 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 16 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 23 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 49 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-03T06:51:02-0500) |

### Triage

Measured mid-change: the shell's findings were being fixed while this run took place. Superseded by the entry
above, which measures the finished code; kept because every run is recorded.


## 2026-12-12 — 1.0.1797089582

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 2 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 16 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 26 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 49 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-03T06:51:02-0500) |

### Triage

Measured after `ps`, `kill` and the SFTP subsystem were complete (race detector clean, 49 targets), before
the new code's three findings (two unchecked writes in `ps`, one in sshd's test) and the shell's older ones
were fixed; superseded by the entries above. Kept because every run is recorded.


## 2026-12-12 — 1.0.1797089250

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 2 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 16 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 24 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 1: 0 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 1 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-03T06:51:02-0500) |

### Triage

**Not a valid race measurement**: the race pass built the tree while the shell's new `ps` and `kill` were
registered but their file was not yet in the BUILD, so every test was skipped ("0 targets passed" is a build
failure, not a clean result). The other scanners' counts stand; the entries above measure the finished code.

## 2026-11-03 — 1.0.1793706398

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 11 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 4 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 46 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 1 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-01T05:21:20-0800) |

### Triage

New code this run: `internal/sntp` (SNTP client) and `cmd/timesyncd` (the clock service) — **zero
findings** in either across every scanner; race detector clean (46 targets). The `#nosec G115`
lines in `sntp/utils.go` are NTP's 32-bit fields, which wrap by design (era 0). Everything below
predates this work and is backlog, unchanged in count by it: golint 5 (comment forms in
`ready`, `runlevel`, `supervise`), golangci-lint 4 (errcheck on `rc`'s table writer; `reapOrphans`
and `Supervisor.fileOf` unused), gosec 11 medium (directory/file modes and variable paths in init's
`osfs` adapter and `rc`'s link editor — modes the runlevel layout wants, paths from service files).
The gitleaks hit is `fssd/internal/proto/s3/harness_test.go` — the nested fssd module's S3 test
vector, allowlisted in fssd's own `.gitleaksignore` (fssd is its own project and posture). This
run's scope now leaves fssd out of Sonar (`sonar.exclusions`/`test.exclusions`), and
`gen_coverage.sh` writes module-prefixed paths Sonar can map (it wrote repo paths before).
SonarQube re-scanned after the run: first 60.6 % new-code coverage (the gate failed: timesyncd's
UDP and clock adapters and `main` had no test); tests added for the exchange against a local
server, its timeout, the clock call's refusal without privilege, the server list and the usage —
then **0 issues, gate OK, new-code coverage 82.6 %**.

## 2026-11-01 — 1.0.1793539397

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 11 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 4 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 15 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-01T05:21:20-0800) |

### Triage

The state after this round's fixes: **new code at zero** in every scanner. Totals are back to the
2026-10-29 baseline — golint 5, gosec 0 high / 11 medium, golangci-lint 4, semgrep 0 — and Sonar is
at 0 issues and 0 hotspots with the gate OK (first analysis of this project: `sonar-project.properties`
and `gen_coverage.sh` were added this round, coverage 65.4 %).

Accepted in the new code, each justified at its line: DES in `rfb` (G405/G502, semgrep use-of-DES),
because VNC authentication *is* DES (RFC 6143 §7.2.2) — mitigated by the per-address lockout, the
permission-checked password file re-read per attempt, and `cmd/vncd/README.md`'s advice to keep it on
the LAN or behind an SSH tunnel; `unsafe` for the framebuffer ioctl (G103); the RFB wire conversions,
routed through `wire16`/`wire32` whose bounds hold by construction (screens past 65,535 are refused
at ServerInit).

Backlog, unchanged and predating this round: gosec's 11 medium (osfs 5, rc/links 3, proc, init/serve,
qservice: file paths from configuration), golint's 5 (comment forms in ready, runlevel, supervise),
golangci-lint's 4 (unchecked `Fprint*` in `rc ask`, two unused functions in init and initd), and
govulncheck's one uncalled module vulnerability.


## 2026-11-01 — 1.0.1793539335

| Check | Result |
|---|---|
| run | complete |
| `golint` | 6 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 11 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 4 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 15 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), 0 hotspot(s) to review, quality gate OK (analysis of 2026-11-01T05:21:20-0800) |

### Triage

The second run, after fixing the first run's findings in new code: gosec, semgrep and golangci-lint
reached zero there. golint went from 5 to 6 — moving `keyBackoff`/`keyMaxInWindow` into a const block
had put the block between `ParseBackoff` and its doc comment. Fixed; the next entry is the run after.


## 2026-11-01 — 1.0.1793539130

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 15 high, 15 medium, 1 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 2 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 7 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 15 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | 0 open issue(s), ? hotspot(s) to review, quality gate ? (analysis of ?) |

### Triage

The first run of this round (`vncd`, `internal/rfb`, the `fbdev` and `passfile` adapters, `vncprobe`).
New-code findings: gosec 15 high G115 (integer conversions onto RFB wire fields) and 4 medium + 1 low
(DES, `unsafe`), semgrep 2 (DES), golangci-lint 3 (unchecked deferred `Close`). Sonar had no analysis
yet (no `sonar-project.properties`); its first scan then showed 6 issues, 1 in new code (an
eight-parameter test helper) and 5 old (three duplicated literals, an identical pair of test methods,
one cognitive-complexity function). All fixed or justified before the next entry; the old ones were
fixed rather than carried, as Rule 24.2 asks.


## 2026-10-29 — 1.0.1793308311

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 0 called by this code; 1 more in required modules, not called |
| `gosec` | 0 high, 11 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 4 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 11 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

Re-run after the toolchain moved to **Go 1.27.3** everywhere (host `~/go/go_current`, `MODULE.bazel` `go_sdk.download`, rules_go 0.65.0, gazelle 0.51.3, `golang.org/x/net` v0.62.0) and the scanners were rebuilt with it (golangci-lint 2.15): **govulncheck 0 reachable**. The stdlib backlog in the entries below is closed. The one item left is GO-2026-5932, `golang.org/x/crypto/openpgp` (unmaintained), present in required modules and **not called** by this code. The x/net items are closed by v0.62.0. Pre-existing gosec/golangci/golint backlog unchanged.

## 2026-10-29 — 1.0.1793304504

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 25 called by this code; 4 more in required modules, not called |
| `gosec` | 0 high, 11 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 4 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 11 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

Re-run after the fixes in the entry below: gosec 12 → 11 (procfs G304 annotated); new code (statsd, stats, procfs) at zero. The 11 gosec / 4 golangci / 5 golint left are the pre-existing init/rc/qservice backlog listed below, plus x/net v0.60.0 and the go1.26.9/.10 stdlib items.

## 2026-10-29 — 1.0.1793304379

| Check | Result |
|---|---|
| run | complete |
| `golint` | 5 finding(s) |
| `go vet` | 0 finding(s) |
| `govulncheck` | 25 called by this code; 4 more in required modules, not called |
| `gosec` | 0 high, 12 medium, 0 low |
| `semgrep` (p/golang, p/owasp-top-ten, p/secrets) | 0 finding(s), 0 scan error(s), exit 0 |
| `golangci-lint` | 4 issue(s) |
| race detector (`bazel test` with rules_go's race config) | exit 0: 11 target(s) passed, 0 failed, 0 data race report(s) |
| `gitleaks` | 0 in the working tree, 0 in this path's history |
| SonarQube | not read (no sonartoken.txt or no sonar-project.properties) |

### Triage

Run during the post-quick_run security pass (first entry for the project).

- **New code (statsd, internal/stats, adapters/procfs) — held to zero:** the only finding was G304 on `procfs.ReadFile` (the collector's fixed /proc and /sys paths, never request input): accepted with `#nosec` and reason after this run. statsd itself was hardened before the run (beat-sampled snapshots, `http.Server` timeouts, CSP/nosniff/frame headers, no directory listings; `statsd_test`).
- **Backlog (pre-existing init/rc/qservice code):** G204 in `adapters/proc` (init launching configured services — by design), G301/G302/G306 directory/file modes 0755/0644 in `osfs`, `rc/links.go`, `init/serve.go`, `qservice` (system directories and logs meant to be world-readable — to be reviewed per path), errcheck on two `fmt.Fprint*` in `rc/ask.go`, unused `reapOrphans` and `(*Supervisor).fileOf`, 5 golint comment-form findings.
- **golang.org/x/net v0.60.0** (HTTP/2 HPACK race, flow-control, trailers; html rendering issues fixed in v0.62.0) arrives through gin's dependency graph from the shared go_deps; raising it is a monorepo `go.mod`/`MODULE.bazel` change, backlog with the SDK bump. `golang.org/x/crypto/openpgp` (unmaintained) is reported as reachable in required modules, not imported by this code.
- **Stdlib (govulncheck):** the scanners read the host toolchain (go1.26.0); the binaries are built by Bazel with go1.26.8 (`MODULE.bazel` `go_sdk.download`), which already contains every fix up to .8. What remains is fixed in go1.26.9/.10: the net/http HTTP/1 and HTTP/2 server/transport issues, net/textproto, crypto/tls ECH, crypto/x509 distrust, html/template, and GO-2026-6604 (`os.Root` junctions — Windows only, not reachable on Linux). **Fix = raise `go_sdk.download` to 1.26.10**, a monorepo-wide toolchain change left to the operator (it rebuilds every project); backlog until then.
