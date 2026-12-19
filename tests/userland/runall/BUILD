load("@rules_cc//cc:defs.bzl", "cc_binary")

# B2.9: runs every program of a directory, each with a time limit: how
# libc-test (tools/toolchain/build_libctest.sh) is run as /init. musl-only.
cc_binary(
    name = "runall",
    srcs = ["runall.c"],
    copts = [
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
    deps = ["//tests/userland/check"],
)
