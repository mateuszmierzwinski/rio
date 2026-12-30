load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# Where a picture is drawn at a zoom and a pan, the zoom's steps, a folder's
# pictures in order and the steps through them. Pure and host-tested.
cc_library(
    name = "view",
    srcs = ["src/view.c"],
    hdrs = ["src/view.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = ["//userland/ui/apps:__subpackages__"],
    deps = ["//userland/ui/canvas"],
)

cc_test(
    name = "view_test",
    size = "small",
    srcs = ["test/view_test.c"],
    copts = _COPTS,
    deps = [":view"],
)

# E5.6: pictures shown, stepped through and zoomed. Built for the board by
# build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-pictures",
    srcs = ["src/pictures_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        "//userland/ui/canvas",
        "//userland/ui/libui",
        ":view",
    ],
)
