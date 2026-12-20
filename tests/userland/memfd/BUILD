load("@rules_cc//cc:defs.bzl", "cc_binary")

# D5.2: a file that is only memory, as Khronos' tests use one; the same static
# binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "memfd_test",
    srcs = ["memfd_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
