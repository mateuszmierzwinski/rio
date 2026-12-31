load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# Files (Matt 2026-12-23: real programs on the desktop): a window of libui
# showing the disk's folders. Its order, paths, grid and history are pure and
# tested on the host; build_board.sh builds /usr/bin/rio-files.
_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "files",
    srcs = [
        "src/files.c",
        "src/shortcut_form.c",
    ],
    hdrs = [
        "src/files.h",
        "src/shortcut_form.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        "//userland/ui/protocol:shortcut",
        ":filekind",
    ],
)

cc_library(
    name = "filekind",
    srcs = ["src/filekind.c"],
    hdrs = ["src/filekind.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "files_test",
    size = "small",
    srcs = ["test/files_test.c"],
    copts = _COPTS,
    deps = [":files"],
)

cc_test(
    name = "filekind_test",
    size = "small",
    srcs = [
        "test/filekind_samples.h",
        "test/filekind_test.c",
    ],
    copts = _COPTS,
    deps = [":filekind"],
)

cc_test(
    name = "filekind_cve_test",
    size = "small",
    srcs = [
        "test/filekind_cve_test.c",
        "test/filekind_samples.h",
    ],
    copts = _COPTS,
    deps = [":filekind"],
)

cc_binary(
    name = "rio-files",
    srcs = [
        "src/files_io.c",
        "src/files_io.h",
        "src/files_main.c",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        "//userland/ui/libui",
        "//userland/ui/protocol:clipboard",
        ":files",
    ],
)
