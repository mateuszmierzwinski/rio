load("@rules_cc//cc:defs.bzl", "cc_binary")

# A write is seen at once by every reader of the file and is the file's for
# good, whenever the kernel chooses to put it on the disk (kernel/filepages.h):
# another descriptor, stat, a mapping, a program run from it, another name of
# it, after a truncate, a removal, a sync. The same static binary runs on
# Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "writebehind_test",
    srcs = ["writebehind_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
    deps = ["//tests/userland/check"],
)
