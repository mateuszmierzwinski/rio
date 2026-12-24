load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")
load("//:version.bzl", "RIO_VERSION")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# What System Settings shows, as lists of facts: the parsers are pure and
# host-tested (a /proc file is text somebody else wrote).
cc_library(
    name = "facts",
    srcs = ["src/facts.c"],
    hdrs = ["src/facts.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "facts_test",
    size = "small",
    srcs = ["test/facts_test.c"],
    copts = _COPTS,
    deps = [":facts"],
)

# System Settings (plan E4.13): a window of libui with a list of views. The
# version it shows is the repository's series; a board build stamps the time
# (build_board.sh), a host build says "not stamped".
cc_binary(
    name = "rio-settings",
    srcs = [
        "src/panes.c",
        "src/panes.h",
        "src/settings_main.c",
    ],
    copts = _COPTS + ['-DRIO_VERSION=\\"' + RIO_VERSION + '\\"'],
    linkopts = ["-lm"],
    deps = [
        ":facts",
        "//userland/ui/libui",
        "//userland/ui/protocol:desktop_settings",
    ],
)
