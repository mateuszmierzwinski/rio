load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# What is put on a picture: the pen's stamp, lines, rectangles, ellipses, the
# flood, the colour picked. Pure and host-tested.
cc_library(
    name = "draw",
    srcs = ["src/draw.c"],
    hdrs = ["src/draw.h"],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
    visibility = ["//userland/ui/apps:__subpackages__"],
    deps = ["//userland/ui/canvas"],
)

# The picture's states to step back and forward through, in bounded memory.
cc_library(
    name = "history",
    srcs = ["src/history.c"],
    hdrs = ["src/history.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/canvas"],
)

# Where things stand in the window, and the tables that go with the places.
cc_library(
    name = "panel",
    srcs = ["src/panel.c"],
    hdrs = ["src/panel.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/canvas"],
)

# A picture written as a PNG file (the repository's stb only reads them).
cc_library(
    name = "png",
    srcs = ["src/png.c"],
    hdrs = ["src/png.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = ["//userland/ui/apps:__subpackages__"],
    deps = ["//userland/ui/canvas"],
)

[cc_test(
    name = "%s_test" % name,
    size = "small",
    srcs = ["test/%s_test.c" % name],
    copts = _COPTS,
    deps = [
        ":%s" % name,
        "//userland/ui/canvas",
        "//userland/ui/canvas:check",
    ],
) for name in [
    "draw",
    "history",
    "panel",
    "png",
]]

# E5.2: pictures drawn and saved on the native toolkit. Built for the board by
# build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-paint",
    srcs = ["src/paint_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        ":draw",
        ":history",
        ":panel",
        ":png",
        "//userland/ui/canvas",
        "//userland/ui/libui",
    ],
)
