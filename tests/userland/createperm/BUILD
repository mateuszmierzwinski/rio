load("@rules_cc//cc:defs.bzl", "cc_binary")

# Who may make a file where: the answers of an open that creates, as root and as nobody.
# musl-only.
cc_binary(
    name = "createperm",
    srcs = ["createperm.c"],
    copts = ["-O2", "-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    target_compatible_with = ["//platforms:musl"],
)
