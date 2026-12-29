load("@rules_cc//cc:defs.bzl", "cc_binary")

# K10.3: pictures from a USB camera (/dev/video0), on the board; this target
# keeps it compiling.
cc_binary(
    name = "camgrab",
    srcs = ["camgrab.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
)
