load("@rules_cc//cc:defs.bzl", "cc_binary")

# The display card with the GPU (plan E2.8): a dumb buffer drawn into by the
# GPU through PRIME. One binary for the Linux oracle and minikern.
cc_binary(
    name = "dumb_gpu",
    srcs = ["dumb_gpu.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-Wno-unused-parameter",
    ],
    deps = ["//tests/gpu/harness"],
)

# E2.2: T5's triangle turning on the display through VK_KHR_display.
cc_binary(
    name = "turning",
    srcs = [
        "//tests/gpu/shaders:triangle_frag",
        "//tests/gpu/shaders:turning_vert",
        "turning.c",
    ],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-Wno-unused-parameter",
    ],
    linkopts = ["-lm"],
    deps = ["//tests/gpu/harness"],
)
