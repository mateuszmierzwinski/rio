load("@rules_cc//cc:defs.bzl", "cc_binary")

# A frame of the video unit read by a processor (VPU_IOC_FRAME_AT and the device's
# mapping, 2026-12-27): for the board only, where the device is. musl-only.
cc_binary(
    name = "vpucopy",
    srcs = ["vpucopy.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = [
        "-pthread",
        "-static",
    ],
)
