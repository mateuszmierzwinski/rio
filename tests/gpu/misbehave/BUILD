load("@rules_cc//cc:defs.bzl", "cc_binary")

# C8.6 and C9.1: programs that hang the GPU or use memory that is not theirs.
# They are run by hand (tests/gpu/README.md), never as part of the ladder.
cc_binary(
    name = "misbehave",
    srcs = [
        "misbehave.c",
        "//tests/gpu/shaders:double_comp",
        "//tests/gpu/shaders:forever_comp",
    ],
    copts = [
        "-std=c11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    deps = ["//tests/gpu/harness"],
)
