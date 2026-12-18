#!/bin/sh
# Writes .bazelrc.user (gitignored) for this checkout: Bazel's C/C++ compiler
# through ccache, with the cache in .cache/ccache, writable in the sandbox.
# These flags need absolute paths, which is why they are not in .bazelrc.
set -eu
root="$(cd "$(dirname "$0")/../.." && pwd)"
mkdir -p "$root/.cache/ccache"
cat > "$root/.bazelrc.user" <<RC
build --repo_env=CC=$root/tools/ccache/clang
build --repo_env=CXX=$root/tools/ccache/clang++
build --action_env=CC=$root/tools/ccache/clang
build --action_env=CXX=$root/tools/ccache/clang++
build --sandbox_writable_path=$root/.cache/ccache
RC
echo "wrote $root/.bazelrc.user"
