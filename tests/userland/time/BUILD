load("@rules_cc//cc:defs.bzl", "cc_binary")

# B2.5: clocks, sleeping, randomness and poll as a libc and Mesa use them; the same static
# binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "time_test",
    srcs = ["time_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
