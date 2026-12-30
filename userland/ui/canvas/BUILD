load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# canvas — the CPU raster of RIO's desktop (plan E4.2). Host tests here; the
# board's numbers from canvas_bench built by build_board.sh.

package(default_visibility = ["//visibility:public"])

_COPTS = [
    "-std=gnu11",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "canvas",
    srcs = [
        "src/blur.c",
        "src/canvas.c",
        "src/glass.c",
        "src/glyphs.c",
        "src/icons.c",
        "src/list.c",
        "src/look.c",
        "src/menubar.c",
        "src/picture.c",
        "src/scale.c",
        "src/shapes.c",
        "src/text.c",
        "src/theme.c",
        "src/wallpaper.c",
    ],
    hdrs = [
        "src/canvas.h",
        "src/effects.h",
        "src/glyphs.h",
        "src/icons.h",
        "src/list.h",
        "src/look.h",
        "src/menubar.h",
        "src/picture.h",
        "src/text.h",
        "src/theme.h",
        "src/wallpaper.h",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
    deps = [
        "//third_party/c/stb:stb_image",
        "//third_party/c/stb:stb_truetype",
    ],
)

cc_library(
    name = "check",
    hdrs = ["test/check.h"],
    strip_include_prefix = "test",
)

[cc_test(
    name = name,
    size = "small",
    srcs = ["test/%s.c" % name],
    copts = _COPTS,
    deps = [
        ":canvas",
        ":check",
    ],
) for name in [
    "canvas_test",
    "effects_test",
    "look_test",
    "menubar_test",
    "picture_test",
    "theme_test",
]]

cc_test(
    name = "text_test",
    size = "small",
    srcs = ["test/text_test.c"],
    copts = _COPTS,
    data = ["//third_party/fonts/go:fonts"],
    deps = [
        ":canvas",
        ":check",
    ],
)

cc_test(
    name = "list_test",
    size = "small",
    srcs = ["test/list_test.c"],
    copts = _COPTS,
    data = ["//third_party/fonts/go:fonts"],
    deps = [
        ":canvas",
        ":check",
    ],
)

cc_binary(
    name = "canvas_bench",
    srcs = ["test/canvas_bench.c"],
    copts = _COPTS,
    deps = [":canvas"],
)
