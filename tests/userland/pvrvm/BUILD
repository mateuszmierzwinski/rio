load("@rules_cc//cc:defs.bzl", "cc_binary")

# C7.3: the GPU's address spaces, to compare with the Linux oracle's. musl-only.
cc_binary(
    name = "pvrvm",
    srcs = ["pvrvm.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    target_compatible_with = ["//platforms:musl"],
)
