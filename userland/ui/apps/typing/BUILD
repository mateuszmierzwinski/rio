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
    # A set of the characters a keyboard types.
    "keyset": [],
    # A seeded source of chance.
    "dice": [],
    # Which finger presses which key, and each finger's colour.
    "fingers": [],
    # The keys of a US keyboard and where each stands.
    "keyboard": [_CANVAS, ":fingers"],
    # What the keyboard and the hands light up for a character.
    "aid": [":fingers", ":keyset"],
    # A key number from the desktop as the character it types.
    "keys": [],
    # The word list, and the words the keys learned so far can type.
    "words": [":keyset"],
    # The keys a learner is weak at.
    "weak": [":keyset"],
    # A text to type made from the words and the keys known.
    "compose": [":dice", ":keyset", ":weak", ":words"],
    # The lessons and their drills.
    "course": [":keyset"],
    # Speed, accuracy, passing, stars.
    "stats": [],
    # One text being typed, and the count of what was struck.
    "drill": [":keyset"],
    # A learner's name.
    "learner": [],
    # Every learner's progress, and its file.
    "progress": [":keyset", ":learner"],
    # The burst of confetti after a pass.
    "confetti": [":dice"],
    # Where things stand in the window, and a text cut into lines.
    "layout": [_CANVAS],
    # The tutor without a window: screens, keys, the clock.
    "app": [
        _CANVAS,
        ":compose",
        ":confetti",
        ":course",
        ":drill",
        ":keys",
        ":keyset",
        ":layout",
        ":learner",
        ":progress",
        ":stats",
        ":weak",
    ],
}

[cc_library(
    name = name,
    srcs = ["src/%s.c" % name],
    hdrs = ["src/%s.h" % name],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = deps,
) for name, deps in _PARTS.items()]

# What a part's test needs beyond the part: the course is checked with the
# composer that makes its word drills and the fingers that type its keys.
_TEST_NEEDS = {
    "course": [":compose", ":fingers"],
}

[cc_test(
    name = "%s_test" % name,
    size = "small",
    srcs = ["test/%s_test.c" % name],
    copts = _COPTS,
    deps = [
        ":%s" % name,
        "//userland/ui/canvas:check",
    ] + deps + _TEST_NEEDS.get(name, []),
) for name, deps in _PARTS.items()]

# The pictures and the screens: drawn with the canvas, tested with a real font.
_DRAWN = [
    ":art",
    ":view",
]

cc_library(
    name = "art",
    srcs = ["src/art.c"],
    hdrs = ["src/art.h"],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
    deps = [
        _CANVAS,
        ":aid",
        ":fingers",
        ":keyboard",
        ":keyset",
    ],
)

cc_library(
    name = "view",
    srcs = ["src/view.c"],
    hdrs = ["src/view.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [":%s" % name for name in _PARTS] + [
        _CANVAS,
        ":art",
    ],
)

# Every screen drawn into a canvas in memory. Given a folder as its one
# argument it also writes each as a PNG there, to be looked at:
#   bazel run //userland/ui/apps/typing:view_test -- /some/folder
cc_test(
    name = "view_test",
    size = "small",
    srcs = ["test/view_test.c"],
    copts = _COPTS,
    data = [
        "//third_party/fonts/go:fonts",
        "//third_party/fonts/inter:fonts",
    ],
    deps = [":%s" % name for name in _PARTS] + _DRAWN + [
        _CANVAS,
        "//userland/ui/apps/paint:png",
        "//userland/ui/canvas:check",
    ],
)

# The adversarial cases (CLAUDE.md Rule 25): hostile progress files, a link
# in the file's place, names that are paths, keys and counts out of bounds.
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

# Typing Tutor. Built for the board by build_board.sh; this target keeps it
# compiling.
cc_binary(
    name = "rio-typing",
    srcs = ["src/typing_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [":%s" % name for name in _PARTS] + _DRAWN + [
        _CANVAS,
        "//userland/ui/libui",
    ],
)
