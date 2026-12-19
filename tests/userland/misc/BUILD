load("@rules_cc//cc:defs.bzl", "cc_binary")

# B2.7: what a program asks about its machine and itself; the same static
# binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "misc_test",
    srcs = ["misc_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
