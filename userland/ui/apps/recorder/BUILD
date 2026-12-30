load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# A WAV file's header, the spectrum of a moment of sound, the clock's text.
# Pure and host-tested.
cc_library(
    name = "wave",
    srcs = ["src/wave.c"],
    hdrs = ["src/wave.h"],
    copts = _COPTS,
    linkopts = ["-lm"],
    strip_include_prefix = "src",
)

cc_test(
    name = "wave_test",
    size = "small",
    srcs = ["test/wave_test.c"],
    copts = _COPTS,
    deps = [":wave"],
)

# E5.12: sound recorded from a microphone and played back, with its spectrum.
# Built for the board by build_board.sh; this target keeps it compiling.
cc_binary(
    name = "rio-recorder",
    srcs = ["src/recorder_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        "//userland/soundd:stream_client",
        "//userland/soundd:usbin",
        "//userland/ui/apps/settings:soundapply",
        "//userland/ui/apps/settings:soundout",
        "//userland/ui/canvas",
        "//userland/ui/libui",
        ":wave",
    ],
)
