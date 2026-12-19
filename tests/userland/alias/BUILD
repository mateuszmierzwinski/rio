load("@rules_cc//cc:defs.bzl", "cc_binary")

# K2.3: the uncached alias of memory (kernel/aliastest.h), on the board only: nowhere else is
# there one, and then it says so and passes. musl-only.
cc_binary(
    name = "alias_test",
    srcs = ["alias_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-static",
    ],
    deps = ["//tests/userland/check"],
)
