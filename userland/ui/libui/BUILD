load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library")

# libui — a program's side of RIO's windows (plan E4.6; X2.1, our own toolkit).
cc_library(
    name = "libui",
    srcs = ["src/ui.c"],
    hdrs = ["src/ui.h"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    strip_include_prefix = "src",
    visibility = ["//visibility:public"],
    deps = [
        "//userland/ui/canvas",
        "//userland/ui/protocol",
    ],
)

cc_binary(
    name = "uidemo",
    srcs = ["src/uidemo_main.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    deps = [":libui"],
)
