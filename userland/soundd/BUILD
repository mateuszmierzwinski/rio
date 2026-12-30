load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# soundd — RIO's sound server (plan E3.2, docs/audio/audio-server-draft.md).
# Its core is plain C and built and tested here on the host; the board's
# build uses the B1 musl toolchain (build_board.sh).

package(default_visibility = ["//visibility:public"])

_COPTS = [
    "-std=gnu11",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "core",
    srcs = [
        "src/engine.c",
        "src/frames.c",
        "src/mix.c",
        "src/resample.c",
        "src/source_tone.c",
        "src/stage.c",
        "src/stage_gain.c",
        "src/stream_source.c",
        "src/usbout.c",
    ],
    hdrs = [
        "src/engine.h",
        "src/frames.h",
        "src/mix.h",
        "src/ports.h",
        "src/resample.h",
        "src/source_tone.h",
        "src/stage.h",
        "src/stage_gain.h",
        "src/stream_source.h",
        "src/streams.h",
        "src/usbout.h",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
)

cc_library(
    name = "stage_audiologic",
    srcs = ["src/stage_audiologic.cc"],
    hdrs = ["src/stage_audiologic.h"],
    copts = ["-O2", "-Wall", "-Wextra"],
    strip_include_prefix = "src",
    deps = [
        "//third_party/c/audiologic",
        ":core",
    ],
)

cc_library(
    name = "check",
    hdrs = ["test/check.h"],
    strip_include_prefix = "test",
)

[cc_test(
    name = name,
    size = "small",
    srcs = ["test/%s.c" % name],
    copts = _COPTS,
    deps = [
        ":check",
        ":core",
        ":usbin",
    ],
) for name in [
    "engine_test",
    "frames_test",
    "mix_test",
    "resample_test",
    "stage_test",
    "stream_source_test",
    "usbin_test",
    "usbout_test",
]]

cc_test(
    name = "stage_audiologic_test",
    size = "small",
    srcs = ["test/stage_audiologic_test.cc"],
    deps = [":stage_audiologic"],
)

# What each part costs per second of audio; built for the board by
# build_board.sh, runs on the host too.
cc_binary(
    name = "soundd_bench",
    srcs = ["test/soundd_bench.c"],
    copts = _COPTS,
    deps = [":stage_audiologic"],
)

# The server: /dev/pcm0 driven by the engine (only the board has the device).
cc_binary(
    name = "soundd",
    srcs = [
        "src/device_pcm.c",
        "src/device_pcm.h",
        "src/device_tap.c",
        "src/device_tap.h",
        "src/soundd_main.c",
        "src/streams_attach.c",
        "src/streams_attach.h",
    ],
    copts = _COPTS,
    deps = [":stage_audiologic"],
)

# The microphones the kernel lists and the one a person chose (Settings and
# the Sound Recorder read it).
cc_library(
    name = "usbin",
    srcs = ["src/usbin.c"],
    hdrs = ["src/usbin.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

# A program's side of the streams (the client library), and a tone through it.
cc_library(
    name = "stream_client",
    srcs = ["src/stream_client.c"],
    hdrs = [
        "src/stream_client.h",
        "src/streams.h",
    ],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_binary(
    name = "streamplay",
    srcs = ["src/streamplay_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [":stream_client"],
)
