load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# motion — a player's moves from a camera's pictures (plan E5.23), for any
# of RIO's games: written once, compiled into each game that uses it.

_COPTS = [
    "-std=gnu11",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
]

_GAMES = ["//userland/ui/apps/games:__subpackages__"]

# Pictures of 160 by 120 luma samples in, the player's moves and outline
# out. Pure and host-tested.
cc_library(
    name = "motion",
    srcs = ["src/motion.c"],
    hdrs = ["src/motion.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = _GAMES,
)

# A camera's uncompressed picture reduced to the kit's luma, and which of a
# camera's sizes to ask for. Pure and host-tested.
cc_library(
    name = "luma",
    srcs = ["src/motion_luma.c"],
    hdrs = ["src/motion_luma.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = _GAMES,
    deps = [":motion"],
)

# The camera reader: a thread of its own that reads the camera and keeps the
# latest moves for a game, which never waits for it; and the board's camera.
cc_library(
    name = "camera",
    srcs = [
        "src/motion_camera.c",
        "src/motion_camera_board.c",
    ],
    hdrs = ["src/motion_camera.h"],
    copts = _COPTS,
    linkopts = ["-pthread"],
    strip_include_prefix = "src",
    visibility = _GAMES,
    deps = [
        ":luma",
        ":motion",
    ],
)

# Pictures made in code for the tests: a room, a player, the camera's noise.
cc_library(
    name = "stage",
    testonly = True,
    srcs = ["test/stage.c"],
    hdrs = ["test/stage.h"],
    copts = _COPTS,
    strip_include_prefix = "test",
    visibility = _GAMES,
    deps = [":motion"],
)

cc_test(
    name = "motion_test",
    size = "small",
    srcs = ["test/motion_test.c"],
    copts = _COPTS,
    deps = [
        "//userland/ui/apps/games/kulki:check",
        ":motion",
        ":stage",
    ],
)

cc_test(
    name = "motion_luma_test",
    size = "small",
    srcs = ["test/motion_luma_test.c"],
    copts = _COPTS,
    deps = [
        "//userland/ui/apps/games/kulki:check",
        ":luma",
    ],
)

# The reader on a camera made in code: never a real one.
cc_test(
    name = "motion_camera_test",
    size = "small",
    srcs = ["test/motion_camera_test.c"],
    copts = _COPTS,
    deps = [
        "//userland/ui/apps/games/kulki:check",
        ":camera",
        ":motion",
        ":stage",
    ],
)

# What a picture costs the kit on this machine, printed; it fails only when
# the kit refused a picture or read no move.
#   bazel run //userland/ui/apps/games/motion:motion_bench
cc_test(
    name = "motion_bench",
    size = "small",
    srcs = ["test/motion_bench.c"],
    copts = _COPTS,
    deps = [
        ":luma",
        ":motion",
        ":stage",
    ],
)
