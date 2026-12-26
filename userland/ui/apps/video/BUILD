load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")

# rio-video (Matt 2026-12-26): a film player of RIO's own, the test vehicle
# for sound and the hardware decoder outside the browser. What it decides
# without a file or a screen is pure and tested here; build_board.sh builds
# /usr/bin/rio-video, which links the system's FFmpeg (the Alpine libraries
# on the board, through their public interface: Matt's word of 2026-12-26).
_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "video",
    srcs = ["src/video.c"],
    hdrs = ["src/video.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "video_test",
    size = "small",
    srcs = ["test/video_test.c"],
    copts = _COPTS,
    deps = [":video"],
)
