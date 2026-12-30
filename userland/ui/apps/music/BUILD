load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")

# rio-music (plan E4.15): a compact music player with a transport, a ten-band
# equaliser and a playlist. What it decides without a file, a decoder, the
# sound server or a screen is pure and tested here. The window's own files
# are compiled here too, to keep them compiling; the three that use FFmpeg
# (media.c, measure.c, player.c) are built only by build_board.sh, which
# links /usr/bin/rio-music against the system's FFmpeg as rio-video's does.
_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# The settings file's text, there and back.
cc_library(
    name = "conf",
    srcs = ["src/conf.c"],
    hdrs = ["src/conf.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [":equaliser"],
)

# Ten peaking filters and a preamp over 16-bit or float stereo.
cc_library(
    name = "equaliser",
    srcs = ["src/equaliser.c"],
    hdrs = ["src/equaliser.h"],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
)

# The last frames given to the sound server, for the spectrum of what is heard.
cc_library(
    name = "heard",
    srcs = ["src/heard.c"],
    hdrs = ["src/heard.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

# A time as a clock, a track's name, a band's, a setting's.
cc_library(
    name = "label",
    srcs = ["src/label.c"],
    hdrs = ["src/label.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

# Where everything stands in the window, and what a pointer there means.
cc_library(
    name = "layout",
    srcs = ["src/layout.c"],
    hdrs = ["src/layout.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/canvas"],
)

# The list, next and previous with repeat and shuffle, .m3u text.
cc_library(
    name = "playlist",
    srcs = ["src/playlist.c"],
    hdrs = ["src/playlist.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

# The window: events, drawing, the chooser, the files. Not a program here:
# its sound (player.h, measure.h) is FFmpeg's and the board's.
cc_library(
    name = "window",
    srcs = [
        "src/chooser.c",
        "src/music_draw.c",
        "src/music_main.c",
        "src/store.c",
    ],
    hdrs = [
        "src/app.h",
        "src/chooser.h",
        "src/measure.h",
        "src/player.h",
        "src/store.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        "//userland/ui/canvas",
        "//userland/ui/libui",
        ":conf",
        ":equaliser",
        ":label",
        ":layout",
        ":playlist",
    ],
)

[cc_test(
    name = name + "_test",
    size = "small",
    srcs = [
        "test/check.h",
        "test/" + name + "_test.c",
    ],
    copts = _COPTS,
    deps = [":" + name],
) for name in [
    "conf",
    "equaliser",
    "heard",
    "label",
    "layout",
    "playlist",
]]
