load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# GPIO Manager (plan E5.24): programs in Lua with init() and loop(), as on
# an Arduino, over the header's pads (userland/gpio).

_COPTS = [
    "-std=gnu11",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# A sketch run over a port: pure but for Lua, host-tested with pretended pads.
cc_library(
    name = "sketch",
    srcs = ["src/sketch.c"],
    hdrs = ["src/sketch.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//third_party/c/lua"],
)

cc_test(
    name = "sketch_test",
    size = "small",
    srcs = ["test/sketch_test.c"],
    copts = _COPTS,
    deps = [":sketch"],
)

# rio-sketch <file.lua>: the sketch run on the header's real pads until it is
# told to end (SIGTERM, SIGINT); what it prints goes to standard output.
cc_binary(
    name = "rio-sketch",
    srcs = ["src/sketch_main.c"],
    copts = _COPTS,
    deps = [
        "//userland/gpio:riogpio",
        ":sketch",
    ],
)
