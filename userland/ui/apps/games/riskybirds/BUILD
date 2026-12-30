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
        ":riskybirds",
        "//userland/ui/apps/games/kulki:check",
    ],
)

# E5.9: Risky Birds. Built for the board by build_board.sh; this target keeps
# it compiling.
cc_binary(
    name = "rio-riskybirds",
    srcs = ["src/riskybirds_main.c"],
    copts = _COPTS,
    deps = [
        ":riskybirds",
        "//userland/ui/apps/games/kulki:scorefile",
        "//userland/ui/canvas",
        "//userland/ui/libui",
    ],
)
