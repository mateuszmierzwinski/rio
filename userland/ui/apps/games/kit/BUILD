load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")

# gamekit — what RIO's games share (plan E5.9), compiled into each of them:
# written once, so that a board, a piece or a search is mended in one place.

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

_GAMES = ["//userland/ui/apps/games:__subpackages__"]

# A board of square cells, glassy pieces, the status strip, the random
# source, the computer player's search. Pure but for its pictures.
cc_library(
    name = "gamekit",
    srcs = ["src/gamekit.c"],
    hdrs = ["src/gamekit.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = _GAMES,
    deps = ["//userland/ui/canvas"],
)

# The window a game lives in: menu bar, "How to play", the loop of events;
# and who plays the second side.
cc_library(
    name = "gameshell",
    srcs = ["src/gameshell.c"],
    hdrs = ["src/gameshell.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = _GAMES,
    deps = [
        ":gamekit",
        "//userland/ui/canvas",
        "//userland/ui/libui",
    ],
)

cc_test(
    name = "gamekit_test",
    size = "small",
    srcs = ["test/gamekit_test.c"],
    copts = _COPTS,
    deps = [
        ":gamekit",
        "//userland/ui/canvas",
        "//userland/ui/canvas:check",
    ],
)

cc_test(
    name = "gameshell_test",
    size = "small",
    srcs = ["test/gameshell_test.c"],
    copts = _COPTS,
    deps = [
        ":gameshell",
        "//userland/ui/canvas:check",
    ],
)
