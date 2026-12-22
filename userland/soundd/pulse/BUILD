load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# RIO's libpulse (plan E3.4): PulseAudio's documented interface, written for
# RIO (clean room, MIT), onto soundd's streams: the simple API and the
# asynchronous one (mainloops, context, streams, introspection, volume) as
# mpv and Firefox (cubeb) use them.

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
    "-D_GNU_SOURCE",
    "-Iuserland/soundd/pulse/src",
]

cc_library(
    name = "pulse",
    srcs = glob(["src/*.c"]) + [
        "src/convert.h",
        "src/internal.h",
    ],
    hdrs = glob(["include/pulse/*.h"]),
    copts = _COPTS,
    includes = ["include"],
    linkopts = [
        "-lm",
        "-lpthread",
    ],
    visibility = ["//visibility:public"],
    deps = ["//userland/soundd:stream_client"],
    alwayslink = True,
)

# The shared library programs load as libpulse.so.0 (cubeb dlopens it).
cc_binary(
    name = "libpulse.so.0",
    additional_linker_inputs = ["libpulse.map"],
    linkopts = [
        "-Wl,--version-script=$(location libpulse.map)",
        "-Wl,-soname,libpulse.so.0",
    ],
    linkshared = True,
    deps = [":pulse"],
)

cc_test(
    name = "pulse_test",
    size = "small",
    srcs = [
        "src/convert.h",
        "test/pulse_test.c",
    ],
    copts = _COPTS,
    deps = [
        "//userland/soundd:check",
        ":pulse",
    ],
)

cc_test(
    name = "abi_test",
    size = "small",
    srcs = ["test/abi_test.c"],
    copts = _COPTS,
    deps = [":pulse"],
)

cc_test(
    name = "async_test",
    size = "small",
    srcs = [
        "src/internal.h",
        "test/async_test.c",
        "test/fake_soundd.c",
        "test/fake_soundd.h",
    ],
    copts = _COPTS,
    deps = [
        "//userland/soundd:check",
        ":pulse",
    ],
)

cc_test(
    name = "dlopen_test",
    size = "small",
    srcs = ["test/dlopen_test.c"],
    copts = _COPTS,
    data = [":libpulse.so.0"],
    linkopts = ["-ldl"],
    deps = ["//userland/soundd:check"],
)

cc_binary(
    name = "pulseasync",
    srcs = ["test/pulseasync.c"],
    copts = _COPTS,
    deps = [":pulse"],
)

cc_binary(
    name = "pulseplay",
    srcs = ["test/pulseplay.c"],
    copts = _COPTS,
    deps = [":pulse"],
)
