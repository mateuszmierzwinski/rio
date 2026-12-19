load("@rules_cc//cc:defs.bzl", "cc_binary")

# B2.3: the signal contract a libc and its programs rely on; the same static
# binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "signal_test",
    srcs = ["signal_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
