load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# E1.1: a picture drawn by the GPU, copied to the framebuffer or to a file
# (tests/gpu/README.md).

SHOW_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "screen",
    srcs = ["screen.c"],
    hdrs = ["screen.h"],
    copts = SHOW_COPTS,
    includes = ["."],
)

cc_test(
    name = "screen_test",
    size = "small",
    srcs = ["screen_test.c"],
    copts = SHOW_COPTS,
    deps = [":screen"],
)

cc_binary(
    name = "show",
    srcs = [
        "//tests/gpu/shaders:triangle_frag",
        "//tests/gpu/shaders:triangle_vert",
        "show.c",
    ],
    copts = SHOW_COPTS,
    deps = [
        "//tests/gpu/harness",
        ":screen",
    ],
)
