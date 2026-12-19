load("@rules_cc//cc:defs.bzl", "cc_binary")

# A descriptor closed under a sleeping call; the same static
# binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "closing_test",
    srcs = ["closing_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
