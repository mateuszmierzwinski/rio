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

# Reads off the screen the number each frame of a numbered film carries, to
# catch frames shown out of order (2026-12-29: VLC drew two of every eighteen
# pictures from another frame's textures). For the board; see barsample.c.
cc_binary(
    name = "barsample",
    srcs = ["barsample.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
)

# A JPEG file decoded by the chip's JPEG unit through /dev/jpeg-decoder, timed
# (plan K10.12). For the board.
cc_binary(
    name = "jpegdec",
    srcs = ["jpegdec.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
)
