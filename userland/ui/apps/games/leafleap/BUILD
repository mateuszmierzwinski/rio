load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# The rules of Leafleap: the beanstalk, Kip, a step of the climb, how it
# ends; and a player made of rules. Pure and host-tested.
cc_library(
    name = "leafleap",
    srcs = [
        "src/leafleap.c",
        "src/pilot.c",
    ],
    hdrs = [
        "src/leafleap.h",
        "src/pilot.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/apps/games/kulki:dice"],
)

# What the player asks of a step, from the keys and the motion kit's moves;
# the sky of a height; the figures of a second. Numbers and words only,
# host-tested one by one.
cc_library(
    name = "play",
    srcs = [
        "src/figures.c",
        "src/steer.c",
        "src/weather.c",
    ],
    hdrs = [
        "src/figures.h",
        "src/steer.h",
        "src/weather.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        "//userland/ui/apps/games/motion",
        "//userland/ui/apps/games/motion:camera",
        ":leafleap",
    ],
)

# The climb as a picture, the player's outline in its corner, and the words
# over it: the canvas's shapes alone, into any canvas (the window's, or one
# in memory).
cc_library(
    name = "painting",
    srcs = [
        "src/cards.c",
        "src/kip.c",
        "src/painting.c",
        "src/panel.c",
        "src/sky.c",
        "src/stalk.c",
    ],
    hdrs = [
        "src/cards.h",
        "src/painting.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        "//userland/ui/apps/games/motion",
        "//userland/ui/canvas",
        ":leafleap",
        ":play",
    ],
)

[cc_test(
    name = name + "_test",
    size = "small",
    srcs = ["test/" + name + "_test.c"],
    copts = _COPTS,
    deps = [
        "//userland/ui/apps/games/kulki:check",
        "//userland/ui/apps/games/motion",
        "//userland/ui/apps/games/motion:camera",
        ":leafleap",
        ":play",
    ],
) for name in [
    "figures",
    "leafleap",
    "pilot",
    "steer",
    "weather",
]]

# The pictures themselves, into a canvas in memory: every stage's sky, every
# kind of leaf, Kip, the outline's panel and the cards, all inside their
# canvas.
cc_test(
    name = "painting_test",
    size = "small",
    srcs = [
        "test/frames.c",
        "test/frames.h",
        "test/painting_test.c",
    ],
    copts = _COPTS,
    data = ["//third_party/fonts/inter:fonts"],
    deps = [
        "//userland/ui/apps/games/kulki:check",
        "//userland/ui/apps/games/motion",
        "//userland/ui/apps/games/motion:stage",
        "//userland/ui/canvas",
        ":leafleap",
        ":painting",
        ":play",
    ],
)

# Host only, for the eye: frames of the game written as PNG files into a
# directory, with no window and no camera (the outline shown is of a player
# made in code), and the time a frame takes.
#   bazel run //userland/ui/apps/games/leafleap:render_frames -- <directory>
cc_binary(
    name = "render_frames",
    testonly = True,
    srcs = [
        "test/frames.c",
        "test/frames.h",
        "test/render_frames.c",
    ],
    copts = _COPTS,
    data = ["//third_party/fonts/inter:fonts"],
    deps = [
        "//userland/ui/apps/games/motion",
        "//userland/ui/apps/games/motion:stage",
        "//userland/ui/apps/paint:png",
        "//userland/ui/canvas",
        ":leafleap",
        ":painting",
        ":play",
    ],
)

# E5.23: Leafleap. Built for the board by build_board.sh; this target keeps
# it compiling.
cc_binary(
    name = "rio-leafleap",
    srcs = ["src/leafleap_main.c"],
    copts = _COPTS,
    deps = [
        "//userland/ui/apps/games/kulki:scorefile",
        "//userland/ui/apps/games/motion:camera",
        "//userland/ui/canvas",
        "//userland/ui/libui",
        "//userland/ui/protocol:pads",
        ":leafleap",
        ":painting",
        ":play",
    ],
)
