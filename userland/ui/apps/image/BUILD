load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# A layer's colours changed: brightness, hue, levels. Pure and host-tested.
cc_library(
    name = "adjust",
    srcs = ["src/adjust.c"],
    hdrs = ["src/adjust.h"],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
    deps = [
        ":select",
        "//userland/ui/canvas",
    ],
)

# The tools, the menus' commands and the keys that ask for them.
cc_library(
    name = "commands",
    srcs = ["src/commands.c"],
    hdrs = ["src/commands.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

# Whole files read and written, and their names' endings.
cc_library(
    name = "fileio",
    srcs = ["src/fileio.c"],
    hdrs = ["src/fileio.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

# The document of layers and what is seen of it.
cc_library(
    name = "layers",
    srcs = ["src/layers.c"],
    hdrs = ["src/layers.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/canvas"],
)

# Where things stand in the window, and what a press there means.
cc_library(
    name = "layout",
    srcs = ["src/layout.c"],
    hdrs = ["src/layout.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        "//userland/ui/apps/paint:draw",
        "//userland/ui/apps/paint:png",
        "//userland/ui/apps/pictures:view",
        "//userland/ui/canvas",
    ],
)

# A picture with its alpha written as a PNG file's bytes.
cc_library(
    name = "pngout",
    srcs = ["src/pngout.c"],
    hdrs = ["src/pngout.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/apps/paint:draw",
        "//userland/ui/apps/paint:png",
        "//userland/ui/apps/pictures:view"],
)

# The editor's own file of layers, read as a hostile file is.
cc_library(
    name = "rimg",
    srcs = ["src/rimg.c"],
    hdrs = ["src/rimg.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        ":layers",
        "//userland/ui/apps/paint:draw",
        "//userland/ui/apps/paint:png",
        "//userland/ui/apps/pictures:view",
    ],
)

# The selection: shapes, the magic wand, combining, bounds.
cc_library(
    name = "select",
    srcs = ["src/select.c"],
    hdrs = ["src/select.h"],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
    deps = [
        "//userland/ui/apps/paint:draw",
        "//userland/ui/apps/paint:png",
        "//userland/ui/apps/pictures:view",
        "//userland/ui/canvas",
    ],
)

# What the tools do to a layer's pixels, through the selection.
cc_library(
    name = "tools",
    srcs = ["src/tools.c"],
    hdrs = ["src/tools.h"],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
    deps = [
        ":layers",
        ":select",
        "//userland/ui/apps/paint:draw",
        "//userland/ui/apps/paint:png",
        "//userland/ui/apps/pictures:view",
        "//userland/ui/canvas",
    ],
)

# A picture turned, mirrored, scaled and given another size.
cc_library(
    name = "transform",
    srcs = ["src/transform.c"],
    hdrs = ["src/transform.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        ":layers",
        ":tools",
    ],
)

# Steps back and forward, in bounded memory.
cc_library(
    name = "undo",
    srcs = ["src/undo.c"],
    hdrs = ["src/undo.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        ":layers",
        ":select",
        "//userland/ui/canvas",
    ],
)

# The zoom's steps, window to picture and back, the picture drawn.
cc_library(
    name = "zoom",
    srcs = ["src/zoom.c"],
    hdrs = ["src/zoom.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        ":select",
        "//userland/ui/apps/paint:draw",
        "//userland/ui/apps/paint:png",
        "//userland/ui/apps/pictures:view",
        "//userland/ui/canvas",
    ],
)

# Each pure part's test, with what it needs besides the part itself.
[cc_test(
    name = "%s_test" % name,
    size = "small",
    srcs = ["test/%s_test.c" % name],
    copts = _COPTS,
    deps = [":%s" % name] + also + [
        "//userland/ui/canvas",
        "//userland/ui/canvas:check",
    ],
) for name, also in {
    "adjust": [":select"],
    "commands": [],
    "fileio": [],
    "layers": [],
    "layout": [":commands"],
    "pngout": ["//userland/ui/apps/paint:draw",
        "//userland/ui/apps/paint:png",
        "//userland/ui/apps/pictures:view"],
    "rimg": [
        ":layers",
        "//userland/ui/apps/paint:draw",
        "//userland/ui/apps/paint:png",
        "//userland/ui/apps/pictures:view",
    ],
    "select": [],
    "tools": [":select"],
    "transform": [],
    "undo": [
        ":layers",
        ":select",
    ],
    "zoom": [":select"],
}.items()]

# E5.3: an image editor of layers on the native toolkit. Built for the board
# by build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-image",
    srcs = [
        "src/app.h",
        "src/app_dialog.c",
        "src/app_doc.c",
        "src/app_draw.c",
        "src/app_edit.c",
        "src/app_files.c",
        "src/app_tools.c",
        "src/image_main.c",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        ":adjust",
        ":commands",
        ":fileio",
        ":layers",
        ":layout",
        ":pngout",
        ":rimg",
        ":select",
        "//userland/ui/apps/paint:draw",
        "//userland/ui/apps/paint:png",
        "//userland/ui/apps/pictures:view",
        ":tools",
        ":transform",
        ":undo",
        ":zoom",
        "//userland/ui/canvas",
        "//userland/ui/libui",
    ],
)
