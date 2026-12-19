load("@rules_cc//cc:defs.bzl", "cc_binary")

# B4.1: the /proc files musl and Mesa read, checked as they use them; the
# same binary runs on Linux (reference) and minikern. musl-only, static.
cc_binary(
    name = "procself",
    srcs = ["procself.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
