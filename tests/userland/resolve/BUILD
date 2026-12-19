load("@rules_cc//cc:defs.bzl", "cc_binary")

# B5.8: musl's loader resolves every dynamic program and library in a root. musl-only.
cc_binary(
    name = "resolve",
    srcs = ["resolve.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
