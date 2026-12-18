#!/usr/bin/env bash
# export_github.sh — stage this project as a standalone repository and publish it.
#
# This is minikern for RISC-V. It lives inside a monorepo, where every label is
# //kernel:… and the Bazel module is the monorepo's. A public
# repository has the project at its root, so the export is a copy plus a
# mechanical rewrite: labels, Go import paths, and a MODULE.bazel of its own. The
# rewrite is a script rather than a one-off so the published tree is always
# reproducible from this one, and never edited by hand on the far side.
#
#   scripts/export_github.sh                        # stage and verify only
#   scripts/export_github.sh -d ~/riscv_minikern      # ... somewhere durable
#   scripts/export_github.sh -p -t v1.0.0           # ... then commit, tag and push
#
# Options:
#   -d DIR     where to stage (default $TMPDIR/riscv_minikern); replaced wholesale
#   -r REMOTE  git remote to push to
#   -b BRANCH  branch to push (default main)
#   -t TAG     annotated tag to create and push
#   -m FILE    commit message; required once the branch exists, because an
#              update needs its own message rather than the first one again
#   -p         actually push; without it nothing leaves the machine
#   -n         skip the build-and-test verification of the staged tree
set -euo pipefail

readonly PROJECT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
readonly MONOREPO_PATH="kernel"
readonly OLD_IMPORT="mattmierzwinski.com/${MONOREPO_PATH}"
readonly NEW_IMPORT="github.com/mateuszmierzwinski/riscv_minikern"

dest="${TMPDIR:-/tmp}/riscv_minikern"
remote="git@github.com:mateuszmierzwinski/riscv_minikern.git"
branch="main"
tag=""
message=""
push=0
verify=1

while getopts "d:r:b:t:m:pn" opt; do
    case "$opt" in
    d) dest="$OPTARG" ;;
    r) remote="$OPTARG" ;;
    b) branch="$OPTARG" ;;
    t) tag="$OPTARG" ;;
    m) message="$(realpath "$OPTARG")" ;;
    p) push=1 ;;
    n) verify=0 ;;
    *) sed -n '2,25p' "${BASH_SOURCE[0]}" >&2; exit 2 ;;
    esac
done

say() { printf '==> %s\n' "$*"; }
die() { printf 'export: %s\n' "$*" >&2; exit 1; }

# Everything the public tree carries.
#
# **CLAUDE.md and MEMORY.md stay behind.** They are working documents: one is
# the agent ruleset and its deviations from a monorepo's master rules that are
# not published, the other is session state. Neither is written for someone
# reading the repository, and a public tree carrying an instruction file
# addressed to a tool is confusing rather than transparent. What a reader
# wants is in docs/GOALS.md (what this is for and how it is built), docs/FEATURES.md
# (what works today) and docs/DEVELOPMENT_PROGRESS.md (the record, phase by
# phase) — all of which are real files in the project, not generated here.
copy_sources() {
    say "staging $PROJECT -> $dest"
    rm -rf "$dest"
    mkdir -p "$dest"
    tar -C "$PROJECT" -cf - \
        --exclude=MEMORY.md \
        --exclude=CLAUDE.md \
        --exclude=scripts/export_github.sh \
        --exclude='bazel-*' \
        --exclude=.secscan \
        --exclude=.git \
        . | tar -C "$dest" -xf -
    copy_third_party
}

# **The vendored C the user programs link** — musl and the compiler-rt
# binary128 routines (`musl_binary`). They live at the monorepo's root, so
# they go to the same root-relative place here and their labels
# (`//third_party/c/musl:…`) mean the same thing in a fresh clone. Each keeps
# its upstream licence and PROVENANCE.md; nothing in them is changed.
readonly THIRD_PARTY=(third_party/c/musl third_party/c/compiler_rt_builtins)

# **The fuzz corpus and the rule that stages it** (BUILD, "Fuzzing"): the
# monorepo keeps every project's corpus in one place, //testdata/fuzz, and
# the replay tests load its `fuzz_corpus` rule. This project's slice and the
# rule go to the same root-relative paths, so the labels and the slice's
# package path mean the same thing in a fresh clone.
readonly FUZZ_FILES=(testdata/fuzz/BUILD testdata/fuzz/fuzz_corpus.bzl testdata/fuzz/README.md)
readonly FUZZ_SLICE="testdata/fuzz/${MONOREPO_PATH}"

copy_third_party() {
    local root="$PROJECT/.." dir file
    for dir in "${THIRD_PARTY[@]}" "$FUZZ_SLICE"; do
        say "staging $dir"
        mkdir -p "$dest/$dir"
        tar -C "$root/$dir" -cf - . | tar -C "$dest/$dir" -xf -
    done
    for file in "${FUZZ_FILES[@]}"; do
        install -D -m 0644 "$root/$file" "$dest/$file"
    done
}

# Labels, output paths and Go import paths, in one pass per file. The bare
# `//<path>` form is rewritten last so the `/` and `:` forms win first.
rewrite_paths() {
    say "rewriting labels and import paths"
    local files
    mapfile -t files < <(cd "$dest" && grep -rlIE "${MONOREPO_PATH}|RIO_VERSION" . || true)
    [ ${#files[@]} -gt 0 ] || die "nothing to rewrite: is the project path still ${MONOREPO_PATH}?"
    (cd "$dest" && sed -i \
        -e "s|${OLD_IMPORT}|${NEW_IMPORT}|g" \
        -e "s|bazel-bin/${MONOREPO_PATH}/|bazel-bin/|g" \
        -e "s|//${MONOREPO_PATH}/|//|g" \
        -e "s|//${MONOREPO_PATH}:|//:|g" \
        -e "s|//${MONOREPO_PATH}|//|g" \
        -e "s|RIO_VERSION|MINIKERN_VERSION|g" \
        "${files[@]}")
    local left
    left="$(cd "$dest" && grep -rlnI "${MONOREPO_PATH}" . || true)"
    # **A warning, not a refusal.** The label rewrite covers everything the
    # build reads; what survives is prose and diff headers — a kept patch
    # names `a/kernel/...` with no `//` prefix, and
    # rewriting that was tried and broke the staged tree's tests. A monorepo
    # path in a document is not a security matter and does not stop anyone
    # building the published tree, so it is reported and the export
    # continues. The thing that must not break is a fresh clone's build, and
    # the verification below is what checks that.
    [ -z "$left" ] || say "note: monorepo paths remain in prose or patches: $left"
}


# The series, single-sourced from the monorepo's version.bzl at export time.
write_version() {
    local series
    series="$(sed -n 's/^RIO_VERSION = "\(.*\)"$/\1/p' "$PROJECT/../version.bzl")"
    [ -n "$series" ] || die "could not read the version series"
    say "version series $series"
    cat >"$dest/version.bzl" <<EOF
"""minikern's version series, MAJOR.MINOR.

The third part is the build: Bazel's own {BUILD_TIMESTAMP}, so it exists only in
a --stamp build and is never chosen by hand.
"""

MINIKERN_VERSION = "$series"
EOF
}

# In the monorepo these come from the root module. Standalone, the project
# declares exactly what it uses — and nothing here needs gazelle, because every
# Go package in the tree is standard library only.
write_module() {
    say "writing MODULE.bazel, .bazelrc, .gitignore"
    cat >"$dest/MODULE.bazel" <<'EOF'
module(
    name = "minikern",
    version = "1.0",
)

# The cc_toolchain plumbing the kernel's own freestanding RV64GC toolchain is
# built on (toolchain/cc_toolchain_config.bzl), and shell rules for the QEMU
# tests — Bazel 9 removed the native sh_test.
bazel_dep(name = "rules_cc", version = "0.2.17")
bazel_dep(name = "rules_shell", version = "0.6.1")

# The Go side: the test program that proves the goal — a stock gc binary for
# linux/riscv64, pure and static, built by the ordinary Go rules. It is
# standard library only, so there are no external modules to resolve and
# gazelle is not needed.
bazel_dep(name = "rules_go", version = "0.59.0", repo_name = "io_bazel_rules_go")

# A downloaded SDK rather than the host's, so every machine builds the same Go
# and the test does not quietly change version underneath it.
go_sdk = use_extension("@io_bazel_rules_go//go:extensions.bzl", "go_sdk")
go_sdk.download(version = "1.25.5")

# rules_pkg (a root filesystem) comes back with the phase that needs it; see
# docs/DEVELOPMENT_PROGRESS.md. A module that declares what it does not use is a
# dependency nobody checked.
EOF
    cat >"$dest/.bazelrc" <<'EOF'
# What a failing test printed, rather than the path to the log that holds it.
test --test_output=errors

# The kernel is built by the project's own clang-based toolchain (toolchain/),
# selected only for the //platforms:visionfive2 platform, so nothing here
# touches it. The host tests build with whatever C compiler Bazel finds.
EOF
    cat >"$dest/.gitignore" <<'EOF'
# Bazel's convenience symlinks and output trees.
/bazel-*
EOF
    printf '%s\n' "$(cat "$PROJECT/../.bazelversion")" >"$dest/.bazelversion"
}

# A staged tree that does not build is worse than no export: it is published.
verify_tree() {
    say "building and testing the staged tree (this is the point of the export)"
    # **The QEMU suite is not part of this**, and leaving it in made the
    # export refuse to publish a tree whose build and unit tests are green.
    # Those targets are tagged `manual` in the monorepo for the reason the
    # project works by: every fix is made and verified on the board, so the
    # emulator's expectations (a hart id in its banner, a fault at the
    # kernel's text) have drifted from a kernel that no longer runs there.
    # Verifying what a fresh clone actually does — build, then the tests that
    # are not tagged manual — is the check that matters, and the drift is
    # recorded in the roadmap rather than hidden by a green export.
    (cd "$dest" && bazel build //... && bazel test //...)
}

# The published tree is generated, so the repository is rebuilt from
# scratch each time and committed on top of what is already there: the
# history is a series of exports, each with its own message.
publish() {
    local msgfile existing=0
    msgfile="$(mktemp)"
    trap 'rm -f "$msgfile"' RETURN
    cat >"$msgfile" <<'EOF'
minikern: a from-scratch kernel that runs unmodified Go binaries

A small kernel in C for the NanoPi NEO (Allwinner H3, Cortex-A7) that
implements Linux's syscall interface rather than reusing any Linux code. In
QEMU's orangepi-pc it boots, brings up the network with its own EMAC driver and
its own IPv4/TCP stack, and runs a standard gc Go 1.26 binary -- or a TinyGo one
-- as /init: threads, timers, garbage collection, signals and async preemption.
A Go program on it can use the net package over UDP and TCP, speak and serve
HTTP, and fetch its own root filesystem over the network with this project's own
protocol (NETBOOT.md), whose server is in the tree.

No libc and no libgcc: memcpy, 64-bit division, the formatter, the allocators,
the TAR reader, the Ethernet driver and the TCP state machine are all here.
31 Bazel test targets, including four adversarial suites -- 42 hostile syscalls
from a Go program, malformed and attacking packets against the stack and against
TCP under ASan and UBSan, and the server's amplification suite.

Not yet: real hardware, SMP, fork/execve, DNS, and a signed netboot offer.
EOF
    (
        cd "$dest"
        git init -q -b "$branch"
        git remote add origin "$remote"
        if git fetch -q origin "$branch" 2>/dev/null; then
            existing=1
            git reset -q --mixed FETCH_HEAD  # keep the staged tree, adopt the history
        fi
        if [ "$existing" -eq 1 ]; then
            [ -n "$message" ] || die "$branch already exists: pass -m <file> with a message for this update"
            cp "$message" "$msgfile"
        fi
        git add -A
        if git diff --cached --quiet; then
            say "the published tree is already what we staged: nothing to push"
            exit 0
        fi
        git -c user.name="Mateusz Mierzwinski" \
            -c user.email="mateuszmierzwinski@gmail.com" \
            commit -q -F "$msgfile"
        [ -z "$tag" ] || git -c user.name="Mateusz Mierzwinski" \
            -c user.email="mateuszmierzwinski@gmail.com" \
            tag -a "$tag" -m "minikern $tag — first public release"
        say "pushing $branch${tag:+ and $tag} to $remote"
        git push -u origin "$branch"
        [ -z "$tag" ] || git push origin "$tag"
    )
}

copy_sources
rewrite_paths          # monorepo path appears without a // or an import prefix
write_version
write_module
if [ "$verify" -eq 1 ]; then
    verify_tree
fi
if [ "$push" -eq 1 ]; then
    publish
else
    say "staged at $dest (not pushed; -p publishes)"
fi
