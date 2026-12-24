load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library")

# Firefox on RIO (docs/ui/firefox-port.md). Firefox itself is built by the
# recipe, build_firefox.sh, outside Bazel: it is a third-party build of
# hours. What is ours builds here: the window client Firefox's headless
# widget draws through, and its demo.
_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "rio_window",
    srcs = ["src/rio_window.c"],
    hdrs = ["src/rio_window.h"],
    copts = _COPTS,
    linkopts = ["-lpthread"],
    strip_include_prefix = "src",
    deps = ["//userland/ui/protocol"],
)

cc_binary(
    name = "rio-window-demo",
    srcs = ["test/rio_window_demo.c"],
    copts = _COPTS,
    deps = [":rio_window"],
)
