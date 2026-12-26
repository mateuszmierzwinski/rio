load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# The GPU test ladder's harness (plan A7.1, tests/gpu/README.md): a headless
# Vulkan context opened through a dlopen'ed loader, PPM output, checksums and
# timing. Host builds here (glibc); the board builds use the musl toolchain
# (plan B1) and, on the Linux oracle, the rootfs's own compiler.

HARNESS_COPTS = [
    "-std=c11",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-Wno-unused-parameter",
]

cc_library(
    name = "harness",
    srcs = [
        "output.c",
        "result.c",
        "vk_compute.c",
        "vk_context.c",
        "vk_graphics.c",
        "vk_image.c",
        "vk_memory.c",
        "vk_result.c",
        "vk_scene.c",
        "vk_texture.c",
    ],
    hdrs = ["harness.h"],
    copts = HARNESS_COPTS,
    includes = ["."],
    linkopts = ["-ldl"],
    visibility = [
        "//tests/gpu:__subpackages__",
        "//userland/ui/accel:__pkg__",  # the accelerant renders on it (plan E2.15)
    ],
    deps = ["@vulkan_headers"],
)

cc_test(
    name = "output_test",
    size = "small",
    srcs = ["output_test.c"],
    copts = HARNESS_COPTS,
    deps = [":harness"],
)

# Needs a Vulkan driver on the machine (the laptop has Intel and lavapipe;
# RIO_VK_DEVICE=llvmpipe picks the software one). Exit 77 = skipped: no loader
# or no device. Manual, because CI and some hosts have neither.
cc_binary(
    name = "vk_selftest",
    srcs = ["vk_selftest.c"],
    copts = HARNESS_COPTS,
    deps = [":harness"],
)

cc_test(
    name = "vk_selftest_test",
    size = "small",
    srcs = ["vk_selftest.c"],
    copts = HARNESS_COPTS,
    tags = ["manual"],
    deps = [":harness"],
)
