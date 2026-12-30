load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# A seeded source of chance, and a best score kept in a file. Small parts a
# shared games kit should own; Risky Birds uses them from here until it does.
cc_library(
    name = "dice",
    srcs = ["src/dice.c"],
    hdrs = ["src/dice.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = ["//userland/ui/apps/games:__subpackages__"],
)

cc_library(
    name = "scorefile",
    srcs = ["src/scorefile.c"],
    hdrs = ["src/scorefile.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = ["//userland/ui/apps/games:__subpackages__"],
)

# The rules of Kulki: the board, a move, lines, one step back. Pure and host-tested.
cc_library(
    name = "kulki",
    srcs = ["src/kulki.c"],
    hdrs = ["src/kulki.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [":dice"],
)

cc_library(
    name = "check",
    testonly = True,
    hdrs = ["test/check.h"],
    strip_include_prefix = "test",
    visibility = ["//userland/ui/apps/games:__subpackages__"],
)

[cc_test(
    name = name + "_test",
    size = "small",
    srcs = ["test/" + name + "_test.c"],
    copts = _COPTS,
    deps = [
        ":check",
        ":" + name,
    ],
) for name in [
    "dice",
    "kulki",
    "scorefile",
]]

# E5.9: Kulki, "five in a row". Built for the board by build_board.sh; this
# target keeps it compiling.
cc_binary(
    name = "rio-kulki",
    srcs = ["src/kulki_main.c"],
    copts = _COPTS,
    deps = [
        ":kulki",
        ":scorefile",
        "//userland/ui/canvas",
        "//userland/ui/libui",
    ],
)
