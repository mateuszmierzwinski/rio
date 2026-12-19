load("@rules_cc//cc:defs.bzl", "cc_binary")

# B2.3: who may signal whom, tried as an attacker would;
# the same static binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "sigperm_test",
    srcs = ["sigperm_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
