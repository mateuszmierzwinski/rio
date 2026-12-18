load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library")

# The GPU test ladder (plan A7.3-A7.9; on minikern D2): one program per test,
# each writing one JSON result line (tests/gpu/README.md). They need a Vulkan
# driver to run, so they are binaries; the runner (A7.10) runs them.

LADDER_COPTS = [
    "-std=c11",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-Wno-unused-parameter",
]

cc_library(
    name = "ladder",
    srcs = ["ladder.c"],
    hdrs = ["ladder.h"],
    copts = LADDER_COPTS,
    includes = ["."],
    deps = ["//tests/gpu/harness"],
)

[cc_binary(
    name = t,
    srcs = [t + ".c"] + shaders,
    copts = LADDER_COPTS,
    visibility = ["//tests/gpu:__subpackages__"],
    deps = [":ladder"],
) for t, shaders in [
    ("t1_instance", []),
    ("t2_buffer", []),
    ("t3_transfer", []),
    ("t4_compute", ["//tests/gpu/shaders:double_comp"]),
    ("t5_triangle", ["//tests/gpu/shaders:triangle_vert", "//tests/gpu/shaders:triangle_frag"]),
    ("t6_texture", ["//tests/gpu/shaders:quad_vert", "//tests/gpu/shaders:textured_frag"]),
    ("t7_blur", ["//tests/gpu/shaders:blur_comp"]),
]]
