load("@rules_cc//cc:defs.bzl", "cc_binary")

# The filesystem's cache serves nothing older than the file: a file mapped or
# run again after it was written, truncated, replaced or removed is the file
# as it is now (kernel/filecache.h). The same static binary runs on Linux
# (the reference) and minikern. musl-only.
cc_binary(
    name = "filecache_test",
    srcs = ["filecache_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
