load("@rules_cc//cc:defs.bzl", "cc_binary")

# E3.8: IPv4 multicast as a program meets it: joining and leaving a group,
# hearing its own datagrams, the TTL and loop options, and the refusals. The
# same static binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "multicast_test",
    srcs = ["multicast_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
