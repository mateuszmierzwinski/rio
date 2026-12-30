load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# A fader without a window or a sound server: level and knob, the wheel, the
# mute's memory, faders laid out in a width, a name cut to its room. Pure and
# host-tested.
cc_library(
    name = "fader",
    srcs = ["src/fader.c"],
    hdrs = ["src/fader.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "fader_test",
    size = "small",
    srcs = ["test/fader_test.c"],
    copts = _COPTS,
    deps = [":fader"],
)

# The inputs there are now and the chosen one, read from the kernel's list
# and the choice file.
cc_library(
    name = "soundin",
    srcs = ["src/soundin.c"],
    hdrs = ["src/soundin.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/soundd:usbin"],
)

# E5.5: the Mixer. Built for the board by build_board.sh; this target keeps
# it compiling.
cc_binary(
    name = "rio-mixer",
    srcs = ["src/mixer_main.c"],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        "//userland/soundd:stream_client",
        "//userland/soundd:usbin",
        "//userland/ui/apps/settings:mixer",
        "//userland/ui/apps/settings:soundapply",
        "//userland/ui/apps/settings:soundout",
        "//userland/ui/canvas",
        "//userland/ui/libui",
        ":fader",
        ":soundin",
    ],
)
