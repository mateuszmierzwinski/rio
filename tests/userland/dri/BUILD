load("@rules_cc//cc:defs.bzl", "cc_binary")

# C6.1: the GPU's nodes as libdrm looks for them (minikern.pvr, or Linux with a GPU). musl-only.
cc_binary(
    name = "dri_test",
    srcs = ["dri_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
