load("@rules_cc//cc:defs.bzl", "cc_binary")

# flock: whole-file locks are an open file description's (shared by dup and
# fork, gone with the last close), many shared or one exclusive; the same
# static binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "flock_test",
    srcs = ["flock_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
    deps = ["//tests/userland/check"],
)
