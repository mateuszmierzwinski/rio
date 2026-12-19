load("@rules_cc//cc:defs.bzl", "cc_binary")

# B2.1/B2.2: the futex and thread-id contract, asked of the kernel directly;
# the same static binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "futex_test",
    srcs = ["futex_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
