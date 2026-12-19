load("@rules_cc//cc:defs.bzl", "cc_binary")

# B2.4: the memory calls a libc, its allocator and its loader rely on; the same static
# binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "memory_test",
    srcs = ["memory_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
