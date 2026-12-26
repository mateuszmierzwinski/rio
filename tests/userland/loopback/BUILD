load("@rules_cc//cc:defs.bzl", "cc_binary")

# A large reply over 127.0.0.1: a thread writes 600 KiB in one blocking
# write, the program reads it all and checks every byte. Before 2026-12-26
# the writer slept for ever after the first 8 KiB (kernel/sock_tcp.c).
# musl-only.
cc_binary(
    name = "loopback",
    srcs = ["loopback.c"],
    copts = ["-Wall", "-Wextra", "-Werror"],
    linkopts = ["-static"],
    target_compatible_with = ["//platforms:musl"],
)
