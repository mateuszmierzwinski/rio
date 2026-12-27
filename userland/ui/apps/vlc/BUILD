load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")

# rio-vlc (plan E4.14): VLC with an interface in RIO's toolkit. The player is
# VLC's own libraries (libvlc, built from source by
# tools/toolchain/build_media_musl.sh: LGPL, through its public interface,
# nothing of it in this repository); the window and its bar are ours. What the
# bar decides without a film or a screen is pure and tested here;
# build_board.sh builds /usr/bin/rio-vlc.
_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "controls",
    srcs = ["src/controls.c"],
    hdrs = ["src/controls.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/canvas"],
)

cc_test(
    name = "controls_test",
    size = "small",
    srcs = ["test/controls_test.c"],
    copts = _COPTS,
    deps = [":controls"],
)
