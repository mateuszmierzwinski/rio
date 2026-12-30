load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# The rules of Crownhop: the board, legal moves, jumps, crowning, draws, the computer player.
# Pure and host-tested.
cc_library(
    name = "crownhop",
    srcs = ["src/crownhop.c"],
    hdrs = ["src/crownhop.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/apps/games/kit:gamekit"],
)

cc_test(
    name = "crownhop_test",
    size = "small",
    srcs = ["test/crownhop_test.c"],
    copts = _COPTS,
    deps = [
        ":crownhop",
        "//userland/ui/apps/games/kit:gamekit",
        "//userland/ui/canvas:check",
    ],
)

# E5.9: Crownhop, RIO's draughts game.
# Built for the board by build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-crownhop",
    srcs = ["src/crownhop_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        ":crownhop",
        "//userland/ui/apps/games/kit:gamekit",
        "//userland/ui/apps/games/kit:gameshell",
        "//userland/ui/canvas",
        "//userland/ui/libui",
    ],
)
