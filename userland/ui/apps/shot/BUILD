load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

_CANVAS = "//userland/ui/canvas"

# The parts with no window, each host-tested: name -> what it needs.
_PARTS = {
    # The command line: what to take, after how long.
    "shotargs": [],
    # Where a screenshot is kept and what it is called.
    "shotname": [],
    # What /dev/fb0 says of itself, checked, and its pixels as a picture.
    "fbgeom": [_CANVAS],
    # The display server's status and window list, read warily.
    "winlist": [_CANVAS],
    # Drags, cuts, fitting, the window's places as the picture's.
    "geom": [_CANVAS],
    # A key as the text it types.
    "keytext": [],
    # The marks on a picture as a list, with undo and redo.
    "marks": [_CANVAS, ":geom"],
    # The marks drawn into a picture at its own size.
    "render": [_CANVAS, ":geom", ":marks", "//userland/ui/apps/paint:draw"],
    # The markup sheet: tools, colours, what the pointer and keys do.
    "editor": [_CANVAS, ":keytext", ":marks", ":render"],
    # Marking a region or a window on the frozen screen.
    "picker": [_CANVAS, ":geom", ":keytext", ":winlist"],
    # Where things stand in the tool's window.
    "panel": [_CANVAS],
    # Screenshots on the disk: new names only, never over a file.
    "store": [_CANVAS, ":shotname", "//userland/ui/apps/paint:png"],
    # The framebuffer device and the display server's window list.
    "screen": [_CANVAS, ":fbgeom", ":winlist"],
}

[cc_library(
    name = name,
    srcs = ["src/%s.c" % name],
    hdrs = ["src/%s.h" % name],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
    deps = deps,
) for name, deps in _PARTS.items()]

[cc_test(
    name = "%s_test" % name,
    size = "small",
    srcs = ["test/%s_test.c" % name],
    copts = _COPTS,
    data = ["//third_party/fonts/go:fonts"] if name == "render" else [],
    deps = [
        ":%s" % name,
        "//userland/ui/canvas:check",
    ] + deps,
) for name, deps in _PARTS.items()]

# The adversarial cases (CLAUDE.md Rule 25): hostile command lines, window
# lists, framebuffer geometries, drags, names and mark lists.
cc_test(
    name = "cve_test",
    size = "small",
    srcs = ["test/cve_test.c"],
    copts = _COPTS,
    deps = [":%s" % name for name in _PARTS] + [
        _CANVAS,
        "//userland/ui/canvas:check",
    ],
)

# Screenshot: the screen, a region or a window as a PNG, with markup.
# Built for the board by build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-shot",
    srcs = [
        "src/full.c",
        "src/full.h",
        "src/pick.c",
        "src/pick.h",
        "src/shot_main.c",
        "src/take.c",
        "src/take.h",
        "src/tool.c",
        "src/tool.h",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [":%s" % name for name in _PARTS] + [
        _CANVAS,
        "//userland/ui/libui",
        "//userland/ui/protocol:clipboard",
    ],
)
