load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# The Terminal (Matt 2026-12-23: real programs on the desktop): a window of
# libui running the shell on a pty. Its screen and keys are pure and tested
# on the host; build_board.sh builds /usr/bin/rio-terminal.
_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "vt",
    srcs = [
        "src/keys.c",
        "src/vt.c",
    ],
    hdrs = [
        "src/keys.h",
        "src/vt.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "vt_test",
    size = "small",
    srcs = ["test/vt_test.c"],
    copts = _COPTS,
    deps = [":vt"],
)

cc_binary(
    name = "rio-terminal",
    srcs = [
        "src/sessions.c",
        "src/sessions.h",
        "src/term_main.c",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        "//userland/ui/libui",
        "//userland/ui/protocol:clipboard",
        ":vt",
    ],
)
