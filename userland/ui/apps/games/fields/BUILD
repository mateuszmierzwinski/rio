load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# The rules of Quokka Fields: the field, opening, flags, the end, the best-times text.
# Pure and host-tested.
cc_library(
    name = "fields",
    srcs = ["src/fields.c"],
    hdrs = ["src/fields.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/apps/games/kit:gamekit"],
)

cc_test(
    name = "fields_test",
    size = "small",
    srcs = ["test/fields_test.c"],
    copts = _COPTS,
    deps = [
        ":fields",
        "//userland/ui/apps/games/kit:gamekit",
        "//userland/ui/canvas:check",
    ],
)

# E5.9: Quokka Fields, RIO's mine-clearing puzzle.
# Built for the board by build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-fields",
    srcs = ["src/fields_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        ":fields",
        "//userland/ui/apps/games/kit:gamekit",
        "//userland/ui/apps/games/kit:gameshell",
        "//userland/ui/canvas",
        "//userland/ui/libui",
    ],
)
