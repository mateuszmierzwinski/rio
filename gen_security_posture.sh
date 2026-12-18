#!/usr/bin/env bash
#
# gen_security_posture.sh — run the security and quality scanners over ONE Go
# project and record what they found as a dated entry at the top of that
# project's SECURITY_POSTURE.md (CLAUDE.md Rule 29).
#
#   ./gen_security_posture.sh userland/quokkaos            # an ordinary run
#   ./gen_security_posture.sh userland/quokkaos --release  # the entry of a release
#
# What it runs, in this order:
#
#   golint          style (deprecated upstream, still asked for)
#   go vet          the toolchain's own correctness checks
#   govulncheck     known vulnerabilities in what the code actually calls
#   gosec           security patterns in Go source
#   semgrep         p/golang, p/owasp-top-ten, p/secrets (telemetry off)
#   golangci-lint   the linter bundle
#   race            the project's tests under the race detector — through
#                   Bazel, not `go test -race` (CLAUDE.md Rule 23.2)
#   gitleaks        secrets in the working tree and in this path's history
#   SonarQube       the open issues and the quality gate of the LAST scan
#                   (run gen_coverage.sh and sonar-scanner first — Rule 24)
#   Binnacle        the same, from Binnacle side by side (gen_binnacle.sh first)
#
# It MEASURES; it does not judge. The entry it writes carries the counts and
# an empty "Triage" section: whoever ran it reads the raw reports under
# <project>/.secscan/ (gitignored), fixes what is real, and writes down what
# is accepted and why. An entry whose triage was never written is unfinished
# work, not a clean bill.
#
# The scanners live in tools/secscan/ (gitignored, per machine). Install:
#
#   export GOBIN=$PWD/tools/secscan/bin GOWORK=off GOFLAGS=-mod=mod
#   go install golang.org/x/lint/golint@latest
#   go install golang.org/x/vuln/cmd/govulncheck@latest
#   go install github.com/securego/gosec/v2/cmd/gosec@latest
#   go install github.com/golangci/golangci-lint/v2/cmd/golangci-lint@latest
#   go install github.com/zricethezav/gitleaks/v8@latest
#   python3 -m venv tools/secscan/semgrep-venv && tools/secscan/semgrep-venv/bin/pip install semgrep
#
# semgrep is a Python program. It is an external scanner, like sonar-scanner
# (Java): nothing in any project's build, test or code generation depends on
# it, which is what the "No Python" constraint is about.
set -uo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# The native scanners read the workspace through `go`: use the SDK MODULE.bazel
# pins (tools/go/go), never the host's older one, which refuses go.work (ORG.md §7).
PATH="$REPO_ROOT/tools/go:$PATH"
export PATH
PROJECT="${1:-}"
RELEASE="${2:-}"
if [ -z "$PROJECT" ] || [ ! -f "$REPO_ROOT/$PROJECT/go.mod" ]; then
    echo "usage: $0 <project path with a go.mod, relative to the repo root> [--release]" >&2
    exit 2
fi
PROJECT="${PROJECT%/}"
PROJECT_DIR="$REPO_ROOT/$PROJECT"
OUT="$PROJECT_DIR/.secscan"
POSTURE="$PROJECT_DIR/SECURITY_POSTURE.md"
BIN="$REPO_ROOT/tools/secscan/bin"
SEMGREP="$REPO_ROOT/tools/secscan/semgrep-venv/bin/semgrep"

# EVERY run is recorded (Rule 29.1) — including one that was interrupted, timed
# out or stopped for a missing scanner. The entry is written by an EXIT trap, so
# there is no way out of this script, past this point, that leaves no trace. A
# check that did not run says "not run"; it is never left looking clean.
NOT_RUN="not run"
GOLINT="$NOT_RUN"; GOVET="$NOT_RUN"; VULN_CALLED="$NOT_RUN"; VULN_MODULES="$NOT_RUN"
GOSEC_HIGH="$NOT_RUN"; GOSEC_MEDIUM="$NOT_RUN"; GOSEC_LOW="$NOT_RUN"
SEMGREP_COUNT="$NOT_RUN"; SEMGREP_ERRORS="$NOT_RUN"; SEMGREP_EXIT="$NOT_RUN"; GOLANGCI="$NOT_RUN"
RACE_EXIT="$NOT_RUN"; RACE_PASSED="$NOT_RUN"; RACE_FAILED="$NOT_RUN"; RACE_DATA="$NOT_RUN"
LEAKS_TREE="$NOT_RUN"; LEAKS_GIT="$NOT_RUN"
STEP="starting"   # the check in progress; empty once every check has finished
# (the trap itself is set below, once write_entry is defined)


# step names the check that is starting, for the screen and for the entry of
# a run that ends inside it.
step() { STEP="$1"; echo "gen_security_posture: $1"; }

# quality_of URL TOKEN_FILE prints what a SonarQube-compatible server (SonarQube
# itself, or Binnacle) says about the last scan of the project $KEY: open
# issues, hotspots to review, the quality gate and when it was analysed. The
# token (a file at the monorepo root) is the basic-auth login, as both expect.
quality_of() {
    local url="$1" file="$REPO_ROOT/$2" auth issues hotspots gate analysed
    if [ -z "$KEY" ] || [ ! -f "$file" ]; then
        echo "not read (no $2 or no sonar-project.properties)"
        return
    fi
    auth="$(cat "$file"):"
    issues="$(curl -s -m 15 -u "$auth" "$url/api/issues/search?componentKeys=$KEY&resolved=false&ps=1" | jq -r '.total // empty' 2>/dev/null)"
    hotspots="$(curl -s -m 15 -u "$auth" "$url/api/hotspots/search?projectKey=$KEY&status=TO_REVIEW&ps=500" | jq -r --arg k "$KEY" '[.hotspots[]? | select(.project == $k)] | length' 2>/dev/null)" # counted by project: Binnacle ignores projectKey (its TASK.md M16)
    gate="$(curl -s -m 15 -u "$auth" "$url/api/qualitygates/project_status?projectKey=$KEY" | jq -r '.projectStatus.status // empty' 2>/dev/null)"
    analysed="$(curl -s -m 15 -u "$auth" "$url/api/project_analyses/search?project=$KEY&ps=1" | jq -r '.analyses[0].date // empty' 2>/dev/null)"
    if [ -n "$issues" ] && [ -n "$analysed" ]; then
        echo "$issues open issue(s), ${hotspots:-?} hotspot(s) to review, quality gate ${gate:-?} (analysis of ${analysed:-?})"
    elif curl -s -m 5 -o /dev/null -f "$url/api/system/status"; then
        echo "not read (the server at $url has no analysis of $KEY: run gen_binnacle.sh first)"
    else
        echo "not read (the server at $url did not answer)"
    fi
}

# write_entry puts this run at the top of SECURITY_POSTURE.md. It is the EXIT
# trap, so it runs however the script ends.
write_entry() {
trap - EXIT
declare -F unstage_generated > /dev/null && unstage_generated
# SonarQube, and Binnacle side by side: what each server says about the LAST
# scan of this project. Not reachable, or no token: said, never guessed.
KEY="$(sed -n 's/^sonar.projectKey=//p' "$PROJECT_DIR/sonar-project.properties" 2>/dev/null)"
SONAR="$(quality_of "http://192.168.86.242:9000" sonartoken.txt)"
BINNACLE="$(quality_of "${BINNACLE_URL:-http://127.0.0.1:8131}" binnacletoken.txt)"

SERIES="$(sed -n 's/^RIO_VERSION = "\(.*\)"$/\1/p' "$REPO_ROOT/version.bzl")"
VERSION="${SERIES:-0.0}.$(date +%s)"
TITLE="## $(date +%Y-%m-%d) — $VERSION"
RUN_STATE="complete"
[ -n "$STEP" ] && RUN_STATE="**INCOMPLETE** — ended during: $STEP. Checks marked \"not run\" did not run; this entry is not a clean posture."
[ "$RELEASE" = "--release" ] && TITLE="$TITLE — RELEASE"

ENTRY="$(cat <<EOF
$TITLE

| Check | Result |
|---|---|
| run | ${RUN_STATE} |${UNLOADED:+
| not loaded | $UNLOADED |}
| \`golint\` | ${GOLINT:-?} finding(s) |
| \`go vet\` | ${GOVET:-?} finding(s) |
| \`govulncheck\` | ${VULN_CALLED:-?} called by this code; ${VULN_MODULES:-0} more in required modules, not called |
| \`gosec\` | ${GOSEC_HIGH} high, ${GOSEC_MEDIUM} medium, ${GOSEC_LOW} low |
| \`semgrep\` (p/golang, p/owasp-top-ten, p/secrets) | ${SEMGREP_COUNT} finding(s), ${SEMGREP_ERRORS} scan error(s), exit ${SEMGREP_EXIT} |
| \`golangci-lint\` | ${GOLANGCI:-0} issue(s) |
| race detector (\`bazel test\` with rules_go's race config) | exit ${RACE_EXIT}: ${RACE_PASSED} target(s) passed, ${RACE_FAILED} failed, ${RACE_DATA} data race report(s) |
| \`gitleaks\` | ${LEAKS_TREE} in the working tree, ${LEAKS_GIT} in this path's history |
| Binnacle (the gate, \`gen_binnacle.sh\`) | ${BINNACLE} |
| SonarQube (optional) | ${SONAR} |

### Triage

_Not written yet. Read the raw reports in \`.secscan/\`, fix what is real, and
replace this paragraph with what was fixed, what is accepted and why._
EOF
)"

HEADER="# Security posture — $(basename "$PROJECT")

What the scanners found, newest first — one entry per run of
\`./gen_security_posture.sh $PROJECT\` (CLAUDE.md Rule 29). Each entry
is dated and carries the version it was measured at (MAJOR.MINOR.BUILD, Rule
28); the entry of a release says RELEASE. The counts are the scanners'; the
triage beneath them is a person's, or an agent's, reading of the raw reports.
"

if [ -f "$POSTURE" ]; then
    # Keep the header (everything before the first entry), then the new
    # entry, then every earlier entry.
    FIRST="$(grep -n '^## ' "$POSTURE" | head -1 | cut -d: -f1)"
    if [ -n "$FIRST" ]; then
        { head -n "$((FIRST - 1))" "$POSTURE"; printf '%s\n\n' "$ENTRY"; tail -n "+$FIRST" "$POSTURE"; } > "$POSTURE.new"
    else
        { cat "$POSTURE"; printf '\n%s\n' "$ENTRY"; } > "$POSTURE.new"
    fi
    mv "$POSTURE.new" "$POSTURE"
else
    printf '%s\n%s\n' "$HEADER" "$ENTRY" > "$POSTURE"
fi

echo "gen_security_posture: wrote the entry \"$TITLE\" to $POSTURE; raw reports in $OUT"
}

trap write_entry EXIT
trap 'exit 130' INT TERM HUP

# tool resolves a scanner: the repo's own copy first, then PATH.
tool() {
    if [ -x "$BIN/$1" ]; then echo "$BIN/$1"; else command -v "$1" 2>/dev/null; fi
}

# Every scanner is checked BEFORE anything runs, and every missing one is
# named in one message: a posture with a scanner silently skipped would read
# as cleaner than it is.
missing=""
for t in golint govulncheck gosec golangci-lint gitleaks; do
    [ -n "$(tool "$t")" ] || missing="$missing $t"
done
[ -x "$SEMGREP" ] || command -v semgrep >/dev/null 2>&1 || missing="$missing semgrep"
if [ -n "$missing" ]; then
    STEP="the scanner check — missing:$missing"
    echo "gen_security_posture: missing scanner(s):$missing — see the install lines at the top of this script" >&2
    exit 3
fi
[ -x "$SEMGREP" ] || SEMGREP="$(command -v semgrep)"

mkdir -p "$OUT"
cd "$PROJECT_DIR" || exit 2


# The native scanners read source files, and a protobuf package has none: Bazel
# generates its Go code at build time (go_proto_library), so `go vet`,
# govulncheck and golangci-lint fail to load every package that imports one —
# and report nothing about it, which reads as clean. stage_generated builds the
# generated packages this project depends on and copies their sources to where
# the Go tools look, for the length of the run; unstage_generated removes them.
# Each staged directory ignores itself, so one left behind by a killed run is
# never committed.
MODULE_PREFIX="github.com/mmierzwinski/monorepo/"
STAGED_DIRS=""
stage_generated() {
    local targets file rel dir
    targets="$(cd "$REPO_ROOT" && bazel query "kind(go_proto_library, deps(//$PROJECT/...))" 2>/dev/null)"
    [ -n "$targets" ] || return 0
    # shellcheck disable=SC2086 — the targets are separate arguments
    ( cd "$REPO_ROOT" && bazel build --output_groups=go_generated_srcs $targets ) > "$OUT/generated.log" 2>&1 || return 1
    # shellcheck disable=SC2086
    for file in $(cd "$REPO_ROOT" && bazel cquery --output=files --output_groups=go_generated_srcs "set($(echo $targets))" 2>/dev/null); do
        rel="${file#*/"$MODULE_PREFIX"}"
        [ "$rel" != "$file" ] || continue
        dir="$REPO_ROOT/$(dirname "$rel")"
        # A directory that is there but EMPTY is a leftover (Bazel's, or a killed
        # run's) and is staged into as well: skipping it left purplemail unread.
        if [ ! -d "$dir" ] || [ -z "$(ls -A "$dir" 2>/dev/null)" ]; then
            mkdir -p "$dir" && echo '*' > "$dir/.gitignore"
            STAGED_DIRS="$STAGED_DIRS $dir"
        fi
        # install, not cp: Bazel's outputs are read-only and cp keeps the mode,
        # so a file listed twice could not be copied over itself.
        case " $STAGED_DIRS " in *" $dir "*) install -m 0644 "$REPO_ROOT/$file" "$dir/" ;; esac
    done
}
unstage_generated() {
    local dir
    for dir in $STAGED_DIRS; do rm -rf "$dir"; done
    STAGED_DIRS=""
}


# A module that go.work does not list is refused by the Go command when it is
# reached through the workspace ("directory prefix . does not contain modules
# listed in go.work"), and every native scanner inherits the refusal — reporting
# nothing, which reads as clean. Scanning it standalone is no answer either: that
# rewrites its go.mod and cannot see the generated packages of its neighbours.
# So the run stops (Rule 29.4 in spirit) and says what to do.
if [ -f "$REPO_ROOT/$PROJECT/go.mod" ] && ! grep -qE "^[[:space:]]*\./$PROJECT\$" "$REPO_ROOT/go.work"; then
    echo "gen_security_posture: $PROJECT has a go.mod but is not listed in go.work — add \"./$PROJECT\" to its use block first; the native scanners cannot load it otherwise" >&2
    exit 1
fi

step "generated sources"; stage_generated || echo "gen_security_posture: could not build the generated Go packages — see $OUT/generated.log" >&2


# PKGS is what the loading scanners (go vet, govulncheck, golangci-lint) are
# pointed at. Normally everything. But one package this host cannot compile — a
# GTK or Qt front end whose headers are not installed, an import of a module the
# go.mod does not list — makes those tools refuse the WHOLE project and report
# nothing, which reads as clean. So the packages that cannot be loaded here are
# found first, written to unloadable.txt and named in the entry, and the rest
# is scanned.
step "loadable packages"
PKGS="./..."
UNLOADED=""
# First: can the Go command load this module AT ALL? When the `go` on PATH is
# older than the `go` line of go.work ("go.work requires go >= 1.27.0 (running
# go 1.26.11)"), `go list` prints that one line and lists nothing — so the
# unloadable list below stays empty, go vet, govulncheck, gosec and
# golangci-lint each print the same error and report no finding, and the entry
# reads as clean. Found 2026-12-06 on the laptop, whose packaged go is a minor
# behind. That is a missing scanner in all but name (Rule 29.4): the run stops,
# and the entry says the checks did not run.
LISTED="$(go list -e -f '{{.ImportPath}}' ./... 2> "$OUT/golist.log" || true)"
if [ -z "$LISTED" ]; then
    echo "gen_security_posture: the Go command cannot load $PROJECT at all: $(head -n 1 "$OUT/golist.log")" >&2
    echo "gen_security_posture: put a matching toolchain first on PATH and run again — Bazel's own is the release the binaries are built with:" >&2
    echo "  PATH=\"\$(bazel info output_base)/external/rules_go++go_sdk+main___download_0_linux_amd64/bin:\$PATH\" $0 $PROJECT" >&2
    exit 1
fi
go list -e -export -f '{{if or .Error .DepsErrors .Incomplete}}{{.ImportPath}}{{end}}' ./... 2> "$OUT/golist.log" | grep . > "$OUT/unloadable.txt" || true
if [ -s "$OUT/unloadable.txt" ]; then
    LOADABLE="$(go list -e -export -f '{{if not (or .Error .DepsErrors .Incomplete)}}{{.ImportPath}}{{end}}' ./... 2>/dev/null | grep . || true)"
    if [ -n "$LOADABLE" ]; then
        PKGS="$LOADABLE"
        UNLOADED="$(wc -l < "$OUT/unloadable.txt") package(s) could not be loaded on this host and were NOT read by go vet, govulncheck or golangci-lint (see \`.secscan/unloadable.txt\`)"
    fi
fi

# count_lines is how many non-empty lines a report holds.
count_lines() { grep -c . "$1" 2>/dev/null || true; }

step "golint";        "$(tool golint)" ./... > "$OUT/golint.txt" 2>&1
GOLINT="$(count_lines "$OUT/golint.txt")"

# shellcheck disable=SC2086 — PKGS is a list of packages
step "go vet";        go vet $PKGS > "$OUT/govet.txt" 2>&1
GOVET="$(grep -vc '^#' "$OUT/govet.txt" 2>/dev/null || true)"

# shellcheck disable=SC2086
step "govulncheck";   "$(tool govulncheck)" -show verbose $PKGS > "$OUT/govulncheck.txt" 2>&1
VULN_CALLED="$(sed -n 's/^Your code is affected by \([0-9]*\) vulnerabilit.*/\1/p' "$OUT/govulncheck.txt" | head -1)"
VULN_MODULES="$(sed -n 's/.*and \([0-9]*\)$/\1/p; s/.* \([0-9]*\) vulnerabilit[a-z]* in modules you require.*/\1/p' "$OUT/govulncheck.txt" | head -1)"
# A module with no third-party requirement gets one line instead of the summary.
# Only when there is no summary at all: the verbose report of a project WITH
# findings also contains that sentence, in its per-symbol section.
if [ -z "$VULN_CALLED" ] && grep -q '^No vulnerabilities found' "$OUT/govulncheck.txt" 2>/dev/null; then VULN_CALLED=0; VULN_MODULES=0; fi

step "gosec"; rm -f "$OUT/gosec.json"; "$(tool gosec)" -quiet -fmt=json -out "$OUT/gosec.json" ./... > "$OUT/gosec.log" 2>&1
# gosec -quiet writes NO report when it finds nothing, which would read as "?".
# A clean exit with no file is zero findings; a failed run with no file stays "?".
if [ ! -f "$OUT/gosec.json" ] && "$(tool gosec)" -quiet ./... > /dev/null 2>&1; then echo '{"Issues":[]}' > "$OUT/gosec.json"; fi
GOSEC_HIGH="$(jq '[.Issues[]? | select(.severity=="HIGH")] | length' "$OUT/gosec.json" 2>/dev/null || echo '?')"
GOSEC_MEDIUM="$(jq '[.Issues[]? | select(.severity=="MEDIUM")] | length' "$OUT/gosec.json" 2>/dev/null || echo '?')"
GOSEC_LOW="$(jq '[.Issues[]? | select(.severity=="LOW")] | length' "$OUT/gosec.json" 2>/dev/null || echo '?')"

step "semgrep"
"$SEMGREP" scan --config p/golang --config p/owasp-top-ten --config p/secrets --metrics=off --quiet \
    --exclude .secscan --json -o "$OUT/semgrep.json" . > "$OUT/semgrep.log" 2>&1
SEMGREP_EXIT=$?
SEMGREP_COUNT="$(jq '.results | length' "$OUT/semgrep.json" 2>/dev/null || echo '?')"
SEMGREP_ERRORS="$(jq '.errors | length' "$OUT/semgrep.json" 2>/dev/null || echo '?')"

# shellcheck disable=SC2086
step "golangci-lint"; "$(tool golangci-lint)" run --max-same-issues 0 --max-issues-per-linter 0 $PKGS > "$OUT/golangci.txt" 2>&1
GOLANGCI="$(sed -n 's/^\([0-9]*\) issues\{0,1\}[:.].*/\1/p' "$OUT/golangci.txt" | tail -1)"

step "race (bazel)"
( cd "$REPO_ROOT" && bazel test --@io_bazel_rules_go//go/config:race --test_timeout=3600 "//$PROJECT/..." --test_output=errors ) > "$OUT/race.txt" 2>&1
RACE_EXIT=$?
RACE_PASSED="$(grep -c ' PASSED ' "$OUT/race.txt" || true)"
RACE_FAILED="$(grep -c ' FAILED ' "$OUT/race.txt" || true)"
RACE_DATA="$(grep -c 'WARNING: DATA RACE' "$OUT/race.txt" || true)"

step "gitleaks"
"$(tool gitleaks)" detect --source . --no-git --no-banner --redact --report-format json \
    --report-path "$OUT/gitleaks-tree.json" > "$OUT/gitleaks-tree.log" 2>&1
( cd "$REPO_ROOT" && "$(tool gitleaks)" detect --source . --no-banner --redact --log-opts="-- $PROJECT" \
    --gitleaks-ignore-path "$PROJECT_DIR" --report-format json --report-path "$OUT/gitleaks-git.json" ) > "$OUT/gitleaks-git.log" 2>&1
LEAKS_TREE="$(jq 'length' "$OUT/gitleaks-tree.json" 2>/dev/null || echo '?')"
LEAKS_GIT="$(jq 'length' "$OUT/gitleaks-git.json" 2>/dev/null || echo '?')"

STEP=""

