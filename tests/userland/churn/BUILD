load("@rules_cc//cc:defs.bzl", "cc_binary")

# Makes, writes, renames, cuts and removes files for as long as it is let:
# the load a power cut is tried against (kernel/test/powercut_qemu_test.sh).
# With the argument-less start it never ends; that is the point. musl-only.
cc_binary(
    name = "churn",
    srcs = ["churn.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
)
