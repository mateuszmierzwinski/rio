load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# The rules of Flipside: the board, legal moves, passes, the end, the computer player.
# Pure and host-tested.
cc_library(
    name = "flipside",
    srcs = ["src/flipside.c"],
    hdrs = ["src/flipside.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/apps/games/kit:gamekit"],
)

cc_test(
    name = "flipside_test",
    size = "small",
    srcs = ["test/flipside_test.c"],
    copts = _COPTS,
    deps = [
        ":flipside",
        "//userland/ui/apps/games/kit:gamekit",
        "//userland/ui/canvas:check",
    ],
)

# E5.9: Flipside, RIO's disc-flipping game.
# Built for the board by build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-flipside",
    srcs = ["src/flipside_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        ":flipside",
        "//userland/ui/apps/games/kit:gamekit",
        "//userland/ui/apps/games/kit:gameshell",
        "//userland/ui/canvas",
        "//userland/ui/libui",
    ],
)
