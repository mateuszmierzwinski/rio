load("@rules_cc//cc:defs.bzl", "cc_binary")

# A reservation whose middle is mapped keeps its guard pages, whatever is mapped and
# unmapped beside it (2026-12-27, found with Firefox); the same static
# binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "mapguard_test",
    srcs = ["mapguard_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
