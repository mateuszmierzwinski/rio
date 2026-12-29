load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# A camera's picture made ready for a window: YUYV into pixels, fitting, the
# sizes offered, a photograph's name. Pure and host-tested.
cc_library(
    name = "frame",
    srcs = ["src/frame.c"],
    hdrs = ["src/frame.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/canvas"],
)

cc_test(
    name = "frame_test",
    size = "small",
    srcs = ["test/frame_test.c"],
    copts = _COPTS,
    deps = [":frame"],
)

# K10.3: the camera's picture in a window, and photographs. Built for the
# board by build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-webcam",
    srcs = ["src/webcam_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        "//userland/ui/canvas",
        "//userland/ui/libui",
        ":frame",
    ],
)
