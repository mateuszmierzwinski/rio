#!/usr/bin/env bash
#
# gen_fuzz.sh — run one Go fuzz target through Bazel and harvest what it finds.
#
# Two directories are involved and they are easy to confuse:
#
#   SEED corpus   //testdata/fuzz/<package>/<FuzzName>/   committed, synced
#                 Replayed on every ordinary `bazel test` as one subtest per
#                 file. This is the regression gate, and it is what this
#                 script fills.
#
#   CACHE corpus  ~/.cache/monorepo-fuzz/<package>/       scratch, never committed
#                 The fuzzer's own working set: inputs that reached a new code
#                 path, kept so the next run starts where the last one stopped.
#                 Deleting it costs time, never correctness.
#
# Fuzzing is run by hand and its output is committed, exactly as mocks are. The
# build never fuzzes — see gen_mocks.sh for the same arrangement.
#
#   ./gen_fuzz.sh //userland/quokkaos/internal/shell:shell_test FuzzShell [10m]
#
set -euo pipefail

readonly LABEL="${1:-}"
readonly FUZZ="${2:-}"
readonly FUZZTIME="${3:-2m}"

if [[ -z "${LABEL}" || -z "${FUZZ}" ]]; then
    echo "usage: $0 //path/to/pkg:target_test FuzzName [fuzztime]" >&2
    echo "example: $0 //userland/quokkaos/internal/shell:shell_test FuzzShell 10m" >&2
    exit 1
fi

readonly PKG_PATH="${LABEL%%:*}"          # //src/go/x/y
readonly PKG_DIR="${PKG_PATH#//}"         # src/go/x/y
readonly TARGET="${LABEL##*:}"            # y_test

readonly SEED="testdata/fuzz/${PKG_DIR}"
readonly CACHE="${HOME}/.cache/monorepo-fuzz/${PKG_DIR//\//_}"
# Where Go drops a crasher: relative to the test's working directory, which
# under Bazel is the package's RUNFILES directory rather than its source. The
# file is always written; it is simply written somewhere a rebuild discards.
readonly FOUND_DIR="bazel-bin/${PKG_DIR}/${TARGET}_/${TARGET}.runfiles/_main/${PKG_DIR}/testdata/fuzz"

mkdir -p "${CACHE}"

echo "==> fuzzing ${LABEL} ${FUZZ} for ${FUZZTIME}"
echo "    seed corpus:  ${SEED}"
echo "    cache corpus: ${CACHE}"

# The target must build before anything is claimed about it. Without this a
# BUILD error further down reads exactly like "the crasher fails the test".
if ! bazel build "${LABEL}" >/dev/null 2>&1; then
    echo "!!! ${LABEL} does not build; nothing was fuzzed" >&2
    bazel build "${LABEL}" 2>&1 | tail -20 >&2
    exit 1
fi

# Clear any crasher left in runfiles by an earlier run, so what is harvested
# below is what THIS run found and not a stale file from the last one.
rm -rf "${FOUND_DIR}"

# --spawn_strategy=local is not a convenience: under sandboxing the cache corpus
# is discarded at the end of the run, so the fuzzer cannot build on its own
# finds. -d=libfuzzer is what makes the run coverage-guided rather than random.
set +e
bazel test "${LABEL}" \
    --@io_bazel_rules_go//go/config:gc_goopts=-d=libfuzzer \
    --test_arg="-test.fuzz=^${FUZZ}\$" \
    --test_arg="-test.fuzztime=${FUZZTIME}" \
    --test_arg=-test.run=XXX \
    --test_arg="-test.fuzzcachedir=${CACHE}" \
    --spawn_strategy=local \
    --nocache_test_results \
    --test_output=all \
    --test_timeout=$((900 + 60))
readonly FUZZ_STATUS=$?
set -e

if [[ ! -d "${FOUND_DIR}" ]]; then
    echo "==> no crasher found; cache corpus now holds $(find "${CACHE}" -type f | wc -l) inputs"
    exit "${FUZZ_STATUS}"
fi

echo "==> harvesting into the central corpus at ${SEED}"
mkdir -p "${SEED}"
cp -r "${FOUND_DIR}/." "${SEED}/"
find "${SEED}" -type f -exec chmod 0644 {} +
find "${SEED}" -type f -printf '    %p\n'

# A harvested crasher is inert until Bazel stages it into the test's runfiles,
# which is what fuzz_corpus does. Without it the file sits in git proving
# nothing, and the target keeps passing.
if ! grep -q 'fuzz_corpus' "${PKG_DIR}/BUILD"; then
    cat >&2 <<EOT

!!! ${PKG_DIR}/BUILD does not stage the central corpus. Add:

        load("//testdata/fuzz:fuzz_corpus.bzl", "fuzz_corpus")

        fuzz_corpus(
            name = "fuzz_corpus",
            package = "${PKG_DIR}",
        )

    and give ${TARGET} its output:

        data = [":fuzz_corpus"],

    Until then the crasher is committed but never replayed.
EOT
    exit 1
fi

# Build first, again: the check below reads a FAILING test as proof the crasher
# replays, and a broken BUILD fails identically.
echo "==> verifying the crasher now fails an ordinary run"
if ! bazel build "${LABEL}" >/dev/null 2>&1; then
    echo "!!! ${PKG_DIR}/BUILD no longer builds after harvesting" >&2
    exit 1
fi
if bazel test "${LABEL}" --nocache_test_results >/dev/null 2>&1; then
    echo "!!! the target still passes — the crasher is not being replayed" >&2
    exit 1
fi
echo "==> confirmed: commit ${SEED}, then fix the bug"
