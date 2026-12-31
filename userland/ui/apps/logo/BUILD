load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

_CANVAS = "//userland/ui/canvas"
_LIBUI = "//userland/ui/libui"
_FONTS = [
    "//third_party/fonts/go:fonts",
    "//third_party/fonts/inter:fonts",
]

# The parts with no window, each host-tested: name -> (its other sources, its
# other headers, what it needs).
_PARTS = {
    # The words Logo knows, their short forms and C-like names, the colours.
    "words": ([], [], []),
    # "Did you mean ...?": the edit distance between two words.
    "suggest": ([], [], []),
    # Classic Logo cut into tokens.
    "lex": ([], [], []),
    # The C-like style cut into tokens.
    "clex": ([], [], [":lex"]),
    # A text compiled into steps: the builder, the classic front end
    # (compile.c) and the C-like one (cfront.c).
    "program": (["src/build.c", "src/compile.c", "src/cfront.c"], [], [":clex", ":lex", ":suggest", ":words"]),
    # The turtle and the list of what it drew.
    "turtle": ([], [], []),
    # The machine that carries a program out in slices.
    "machine": ([], [], [":program", ":turtle", ":words"]),
    # A mistake said in words a child can act on.
    "message": ([], [], [":program", ":words"]),
    # A program run to its end with nobody watching.
    "runner": ([], [], [":machine", ":program", ":turtle"]),
    # A drawing as geometry: tidied, placed, measured.
    "figure": ([], [], [":turtle"]),
    # Whether a drawing is the picture a task asked for.
    "taskcheck": ([], [], [":figure", ":program", ":turtle", ":words"]),
    # The course, the gallery, what is said to each verdict.
    "lessons": ([], [], [":taskcheck", ":program"]),
    # What the tutor is doing: story, task, hints, verdicts.
    "tutor": ([], [], [":taskcheck", ":lessons", ":program"]),
    # The stars, kept in a small file read warily.
    "progress": ([], [], [":lessons"]),
    # Programs and pictures on the disk: never over a file unasked, never through a link.
    "store": ([], [], [":program"]),
    # A key as the text it types.
    "keys": ([], [], []),
    # The program editor's text and caret.
    "textarea": ([], [], [":keys"]),
    # The command line and its history.
    "cmdline": ([], [], [":keys"]),
    # The log under the field.
    "logbook": ([], [], []),
    # Text broken into the lines that fit a width.
    "wrap": ([], [], [_CANVAS]),
    # Where things stand in the window.
    "layout": ([], [], [_CANVAS]),
    # Polygons, ellipses, thick lines and stars out of triangles.
    "shapes": ([], [], [_CANVAS]),
    # Quill the quokka, drawn in code.
    "quokka": ([], [], [_CANVAS, ":shapes", ":tutor"]),
    # The field as pixels, and the turtle seen from above.
    "fieldview": ([], [], [_CANVAS, ":shapes", ":turtle", "//userland/ui/apps/paint:draw"]),
    # Everything the program is, but for its window.
    "app": (["src/app_files.c", "src/app_run.c"], ["src/app_parts.h"], [
        _CANVAS,
        ":taskcheck",
        ":cmdline",
        ":fieldview",
        ":figure",
        ":keys",
        ":layout",
        ":lessons",
        ":logbook",
        ":machine",
        ":message",
        ":program",
        ":progress",
        ":runner",
        ":store",
        ":textarea",
        ":turtle",
        ":tutor",
        "//userland/ui/apps/paint:png",
    ]),
    # The menu bar.
    "menus": ([], [], [":app", _CANVAS, _LIBUI]),
    # The window's picture, on any canvas.
    "view": (["src/view_cards.c"], ["src/view_parts.h"], [
        _CANVAS,
        _LIBUI,
        ":app",
        ":keys",
        ":layout",
        ":menus",
        ":quokka",
        ":shapes",
        ":words",
        ":wrap",
    ]),
}

cc_library(
    name = "testing",
    testonly = True,
    hdrs = ["test/ran.h"],
    strip_include_prefix = "test",
    deps = [":machine", ":program", ":turtle"],
)

[cc_library(
    name = name,
    srcs = ([] if name == "program" else ["src/%s.c" % name]) + more,
    hdrs = ["src/%s.h" % name] + headers,
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
    # The editor's text, its keys and the log are used by the GPIO Manager too.
    visibility = ["//userland/ui/apps:__subpackages__"] if name in ("keys", "logbook", "textarea") else None,
    deps = deps,
) for name, (more, headers, deps) in _PARTS.items()]

# What every test may use beside its own part: a program run to its end, and
# for the tests of what is shown, the measures of the window.
_TEST_EXTRAS = [
    ":layout",
    ":testing",
    ":wrap",
]

# Each part's own test. The program's two front ends have one each.
[cc_test(
    name = "%s_test" % name,
    size = "small",
    srcs = ["test/%s_test.c" % name],
    copts = _COPTS,
    data = _FONTS,
    deps = [
        ":%s" % name,
        "//userland/ui/canvas:check",
    ] + deps + [extra for extra in _TEST_EXTRAS if extra != ":%s" % name and extra not in deps],
) for name, (_, _, deps) in _PARTS.items()]

cc_test(
    name = "cfront_test",
    size = "small",
    srcs = ["test/cfront_test.c"],
    copts = _COPTS,
    deps = [
        "//userland/ui/canvas:check",
        ":machine",
        ":message",
        ":program",
        ":runner",
        ":testing",
    ],
)

# The adversarial cases (CLAUDE.md Rule 25): endless loops and recursion,
# oversized and garbage programs in both styles, hostile numbers, a hostile
# progress file, links and names in the save folder.
cc_test(
    name = "cve_test",
    size = "small",
    srcs = ["test/cve_test.c"],
    copts = _COPTS,
    deps = [":%s" % name for name in _PARTS] + [
        _CANVAS,
        "//userland/ui/canvas:check",
        ":testing",
    ],
)

# Not a test: draws the window, the field, the lesson list and the tutor's
# faces into PNG files in the folder given, so that somebody can look at
# them (bazel run //userland/ui/apps/logo:render_shots -- <folder>).
cc_binary(
    name = "render_shots",
    testonly = True,
    srcs = ["test/render_shots.c"],
    copts = _COPTS,
    data = _FONTS,
    deps = [
        _CANVAS,
        "//userland/ui/apps/paint:png",
        ":app",
        ":menus",
        ":quokka",
        ":view",
    ],
)

# Logo: a turtle, a tutor and a course, in classic Logo and a C-like style.
# Built for the board by build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-logo",
    srcs = [
        "src/chooser.c",
        "src/chooser.h",
        "src/logo_main.c",
        "src/window_ask.c",
        "src/window_ask.h",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        _CANVAS,
        _LIBUI,
        ":app",
        ":menus",
        ":view",
    ],
)
