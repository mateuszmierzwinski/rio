load("@rules_cc//cc:defs.bzl", "cc_binary")

# The close-on-exec bit: set and read by fcntl, honoured by exec.
# musl-only.
cc_binary(
    name = "cloexec",
    srcs = ["cloexec.c"],
    copts = ["-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    target_compatible_with = ["//platforms:musl"],
)
