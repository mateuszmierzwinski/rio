load("@rules_cc//cc:defs.bzl", "cc_binary")

# B2.6: opening, naming, describing and listing files as a libc uses them; the same static
# binary runs on Linux (the reference) and minikern. musl-only.
cc_binary(
    name = "files_test",
    srcs = ["files_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
