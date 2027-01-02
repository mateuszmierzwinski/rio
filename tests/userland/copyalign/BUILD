load("@rules_cc//cc:defs.bzl", "cc_binary")

# Copies between the kernel and a program at every alignment of the program's buffer.
# musl-only.
cc_binary(
    name = "copyalign",
    srcs = ["copyalign.c"],
    copts = ["-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    target_compatible_with = ["//platforms:musl"],
)
