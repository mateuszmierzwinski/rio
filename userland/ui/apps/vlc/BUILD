load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")

# rio-vlc (plan E4.14, E4.27): VLC with an interface in RIO's toolkit. The
# player is VLC's own libraries (libvlc, built from source by
# tools/toolchain/build_media_musl.sh: LGPL, through its public interface,
# nothing of it in this repository); the window, its bar, its menus and its
# panels are ours. What they decide without a film or a screen is pure and
# tested here; build_board.sh builds /usr/bin/rio-vlc (src/vlc_main.c, the
# only source that needs VLC and the GPU).
_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# Kept by its first name: the bar was the first of the parts.
cc_library(
    name = "controls",
    srcs = [
        "src/adjust.c",
        "src/adjust_panel.c",
        "src/clicks.c",
        "src/controls.c",
        "src/eq_panel.c",
        "src/layout.c",
        "src/panel.c",
        "src/slider.c",
        "src/speed.c",
        "src/tracks.c",
    ],
    hdrs = [
        "src/adjust.h",
        "src/adjust_panel.h",
        "src/clicks.h",
        "src/controls.h",
        "src/eq_panel.h",
        "src/layout.h",
        "src/panel.h",
        "src/slider.h",
        "src/speed.h",
        "src/tracks.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/canvas"],
)

[cc_test(
    name = name,
    size = "small",
    srcs = [
        "test/check.h",
        "test/%s.c" % name,
    ],
    copts = _COPTS,
    deps = [":controls"],
) for name in [
    "adjust_test",
    "clicks_test",
    "controls_test",
    "eq_panel_test",
    "layout_test",
    "lists_test",
]]
