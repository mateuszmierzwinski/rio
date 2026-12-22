load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# RIO's libpulse (plan E3.4): PulseAudio's documented interface, written for
# RIO (clean room, MIT), onto soundd's streams. The simple API first.

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "pulse_simple",
    srcs = [
        "src/convert.c",
        "src/convert.h",
        "src/error.c",
        "src/sample.c",
        "src/simple.c",
    ],
    hdrs = glob(["include/pulse/*.h"]),
    copts = _COPTS + ["-Iuserland/soundd/pulse/src"],
    includes = ["include"],
    linkopts = ["-lm"],
    visibility = ["//visibility:public"],
    deps = ["//userland/soundd:stream_client"],
)

cc_test(
    name = "pulse_test",
    size = "small",
    srcs = [
        "src/convert.h",
        "test/pulse_test.c",
    ],
    copts = _COPTS + ["-Iuserland/soundd/pulse/src"],
    deps = [
        ":pulse_simple",
        "//userland/soundd:check",
    ],
)

cc_binary(
    name = "pulseplay",
    srcs = ["test/pulseplay.c"],
    copts = _COPTS,
    deps = [":pulse_simple"],
)
