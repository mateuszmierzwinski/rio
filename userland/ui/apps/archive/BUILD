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
    # Where bsdtar and bsdcat are, and what may stand in for them.
    "tools": [],
    # What a file is by its first bytes; the suffixes archives go by.
    "kind": [],
    # An archive's entries as a bounded list.
    "entries": [],
    # bsdtar's mtree listing read into entries, warily.
    "mtree": [":entries"],
    # The checks before extracting: names that climb out, links that point out, bombs.
    "safe": [],
    # The archive's own names (bsdtar -t), each checked.
    "names": [":safe"],
    # A name as a pattern bsdtar reads as that name and nothing else.
    "pattern": [":entries"],
    # The words bsdtar and bsdcat are run with.
    "command": [":entries", ":pattern"],
    # A tool's last words and its progress.
    "tail": [],
    # Sizes, dates and kinds in words.
    "fmt": [],
    # Which rows are selected, and what a click does to that.
    "select": [],
    # The flat list of names as folders to walk, sorted.
    "tree": [":entries"],
    # What the things made are called.
    "outname": [":kind"],
    # The command line.
    "args": [":kind"],
    # What an extraction will do, before it does it.
    "plan": [":entries", ":safe"],
    # The disk: first bytes, free room, new names, what is there already.
    "place": [":entries", ":kind", ":outname", ":plan", ":safe"],
    # A tool run as a child, read a little at a time.
    "runner": [],
    # Where things stand in the windows.
    "layout": [_CANVAS],
    # A piece of work from start to end: open, extract, unpack, pack.
    "flow": [
        ":command",
        ":entries",
        ":fmt",
        ":kind",
        ":mtree",
        ":names",
        ":outname",
        ":pattern",
        ":place",
        ":plan",
        ":runner",
        ":safe",
        ":tail",
    ],
}

# The tests that run a stand-in for bsdtar.
_WITH_THE_STAND_IN = ["flow"]

[cc_library(
    name = name,
    srcs = ["src/%s.c" % name],
    hdrs = ["src/%s.h" % name],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = deps,
) for name, deps in _PARTS.items()]

[cc_test(
    name = "%s_test" % name,
    size = "small",
    srcs = ["test/%s_test.c" % name],
    args = ["$(rootpath :fake_bsdtar)"] if name in _WITH_THE_STAND_IN else [],
    copts = _COPTS,
    data = [":fake_bsdtar"] if name in _WITH_THE_STAND_IN else [],
    deps = [
        ":%s" % name,
        "//userland/ui/canvas:check",
    ] + deps,
) for name, deps in _PARTS.items()]

# A stand-in for bsdtar that the tests run: it answers from a script kept in
# the "archive" it is given, so no test needs the real tool on the host.
cc_binary(
    name = "fake_bsdtar",
    testonly = True,
    srcs = ["test/fake_bsdtar.c"],
    copts = _COPTS,
)

# The adversarial cases (CLAUDE.md Rule 25): names that climb out, links
# that point out, bombs, names read as options or patterns, kinds told by
# suffix alone, and hostile listings.
cc_test(
    name = "cve_test",
    size = "small",
    srcs = ["test/cve_test.c"],
    args = ["$(rootpath :fake_bsdtar)"],
    copts = _COPTS,
    data = [":fake_bsdtar"],
    deps = [":%s" % name for name in _PARTS] + [
        _CANVAS,
        "//userland/ui/canvas:check",
    ],
)

# Archives: what an archive holds, extracted, and archives made.
# Built for the board by build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-archive",
    srcs = [
        "src/archive_main.c",
        "src/chooser.c",
        "src/chooser.h",
        "src/face.c",
        "src/face.h",
        "src/keys.h",
        "src/small.c",
        "src/small.h",
        "src/window.c",
        "src/window.h",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [":%s" % name for name in _PARTS] + [
        _CANVAS,
        "//userland/ui/libui",
    ],
)
