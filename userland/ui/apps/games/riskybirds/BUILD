load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# The simulation of Risky Birds: the leader, the flock, what comes at them,
# the score, the fixed step's clock. Pure and host-tested.
cc_library(
    name = "riskybirds",
    srcs = ["src/riskybirds.c"],
    hdrs = ["src/riskybirds.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/apps/games/kulki:dice"],
)

cc_test(
    name = "riskybirds_test",
    size = "small",
    srcs = ["test/riskybirds_test.c"],
    copts = _COPTS,
    deps = [
        "//userland/ui/apps/games/kulki:check",
        ":riskybirds",
    ],
)

# The look's pure parts: the story and its stages, the stages' colours, the
# scenery from a seed, a bird's wing beat, the motes, and what the picture
# remembers of a flight. Numbers only, host-tested one by one.
cc_library(
    name = "look",
    srcs = [
        "src/figures.c",
        "src/lore.c",
        "src/motes.c",
        "src/palette.c",
        "src/plumage.c",
        "src/scene.c",
        "src/scenery.c",
    ],
    hdrs = [
        "src/figures.h",
        "src/lore.h",
        "src/motes.h",
        "src/palette.h",
        "src/plumage.h",
        "src/scene.h",
        "src/scenery.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        "//userland/ui/apps/games/kulki:dice",
        ":riskybirds",
    ],
)

# The field as a picture, the words over it and the story's opening: the
# canvas's shapes alone, into any canvas (the window's, or one in memory).
cc_library(
    name = "painting",
    srcs = [
        "src/backdrop.c",
        "src/brush.c",
        "src/cards.c",
        "src/flock.c",
        "src/opening.c",
        "src/painting.c",
        "src/world_behind.c",
        "src/world_front.c",
        "src/world_hazards.c",
    ],
    hdrs = [
        "src/brush.h",
        "src/cards.h",
        "src/opening.h",
        "src/painting.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        "//userland/ui/canvas",
        ":look",
        ":riskybirds",
    ],
)

[cc_test(
    name = name + "_test",
    size = "small",
    srcs = ["test/" + name + "_test.c"],
    copts = _COPTS,
    deps = [
        "//userland/ui/apps/games/kulki:check",
        ":look",
        ":riskybirds",
    ],
) for name in [
    "figures",
    "lore",
    "motes",
    "palette",
    "plumage",
    "scene",
    "scenery",
]]

# The pictures themselves, into a canvas in memory: every stage and every
# scene of the opening is drawn, stays inside its canvas, and stays inside
# its budget of drawing operations.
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
        "//userland/ui/canvas",
        ":look",
        ":painting",
        ":riskybirds",
    ],
)

# Host only, for the eye: one frame of each stage and of each opening scene
# written as PNG files into a directory, and the time a frame takes.
#   bazel run //userland/ui/apps/games/riskybirds:render_frames -- <directory>
cc_binary(
    name = "render_frames",
    testonly = True,
    srcs = [
        "test/before.c",
        "test/before.h",
        "test/frames.c",
        "test/frames.h",
        "test/render_frames.c",
    ],
    copts = _COPTS,
    data = ["//third_party/fonts/inter:fonts"],
    deps = [
        "//userland/ui/apps/paint:png",
        "//userland/ui/canvas",
        ":look",
        ":painting",
        ":riskybirds",
    ],
)

# E5.9: Risky Birds. Built for the board by build_board.sh; this target keeps
# it compiling.
cc_binary(
    name = "rio-riskybirds",
    srcs = ["src/riskybirds_main.c"],
    copts = _COPTS,
    deps = [
        "//userland/ui/apps/games/kulki:scorefile",
        "//userland/ui/canvas",
        "//userland/ui/libui",
        "//userland/ui/protocol:pads",
        ":look",
        ":painting",
        ":riskybirds",
    ],
)
