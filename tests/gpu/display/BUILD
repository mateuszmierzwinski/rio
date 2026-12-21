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
