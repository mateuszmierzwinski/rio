load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# The desk calculator with no window: keys in, the display's text out, in
# decimal. Pure and host-tested.
cc_library(
    name = "calc",
    srcs = ["src/calc.c"],
    hdrs = ["src/calc.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "calc_test",
    size = "small",
    srcs = ["test/calc_test.c"],
    copts = _COPTS,
    deps = [":calc"],
)

# E5.1: a calculator on the native toolkit.
# Built for the board by build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-calc",
    srcs = ["src/calc_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        "//userland/ui/canvas",
        "//userland/ui/libui",
        "//userland/ui/protocol:clipboard",
        ":calc",
    ],
)
