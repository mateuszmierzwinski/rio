#!/usr/bin/env bash
#
# gen_shell_goldens.sh — regenerate the shell's differential-test goldens.
#
# The corpus is internal/shell/testdata/diff/<topic>.cases: cases separated
# by lines "#### <name>". Each case is run here by the reference shell,
# `bash --posix` (there is no dash on the build host), and what it printed
# and its exit status are written to <topic>.golden next to it. The Bazel
# test (TestDifferentialCorpus) runs the same cases through internal/shell
# and compares against the goldens; it never runs bash itself.
#
# Every case runs in a fresh empty directory, with a fixed, minimal
# environment and the C locale, from a file named case.sh (so $0 and the
# "case.sh: line N:" prefix of error messages match), standard input
# /dev/null, and a 10-second limit.
#
# Golden format, per case:
#   #### <name>
#   status <n>
#   stdout <byte count>
#   <bytes>
#   stderr <byte count>
#   <bytes>
#
# Usage: ./gen_shell_goldens.sh [topic …]     (default: every topic)
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CORPUS="${HERE}/internal/shell/testdata/diff"
WORK="$(mktemp -d)"
trap 'rm -rf "${WORK}"' EXIT

# split_cases writes each case of a .cases file to $2/NNNN, and its name to
# $2/NNNN.name.
split_cases() {
    awk -v dir="$2" '
        /^#### / { if (file != "") close(file); n++; file = sprintf("%s/%04d", dir, n); print substr($0, 6) > (file ".name"); close(file ".name"); printf "" > file; next }
        n > 0    { print > file }
    ' "$1"
}

# run_case runs one case file under bash --posix and appends its golden.
run_case() {
    local script="$1" name="$2" golden="$3" dir status
    dir="$(mktemp -d "${WORK}/run.XXXXXX")"
    cp "${script}" "${dir}/case.sh"
    set +e
    (cd "${dir}" && env -i LC_ALL=C PATH=/usr/bin:/bin HOME=/home/quokka \
        timeout 10 bash --posix case.sh </dev/null >"${WORK}/out" 2>"${WORK}/err")
    status=$?
    set -e
    {
        printf '#### %s\nstatus %d\n' "${name}" "${status}"
        printf 'stdout %d\n' "$(wc -c <"${WORK}/out")"
        cat "${WORK}/out"
        printf '\nstderr %d\n' "$(wc -c <"${WORK}/err")"
        cat "${WORK}/err"
        printf '\n'
    } >>"${golden}"
    rm -rf "${dir}"
}

# gen_topic regenerates one topic's golden file.
gen_topic() {
    local cases="$1" golden="${1%.cases}.golden" parts="${WORK}/parts" f
    rm -rf "${parts}" && mkdir -p "${parts}"
    split_cases "${cases}" "${parts}"
    : >"${golden}"
    for f in "${parts}"/[0-9][0-9][0-9][0-9]; do
        [ -e "${f}" ] || continue
        run_case "${f}" "$(cat "${f}.name")" "${golden}"
    done
    echo "$(grep -c '^#### ' "${golden}") case(s) -> ${golden#"${HERE}/"}"
}

if [ "$#" -gt 0 ]; then
    for topic in "$@"; do gen_topic "${CORPUS}/${topic}.cases"; done
else
    for cases in "${CORPUS}"/*.cases; do gen_topic "${cases}"; done
fi
