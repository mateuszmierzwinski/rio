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

# How the computer gets its address: the file the Network view writes and
# rio-network applies, and the checks on what a person typed (pure).
cc_library(
    name = "netconf",
    srcs = ["src/netconf.c"],
    hdrs = ["src/netconf.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "netconf_test",
    size = "small",
    srcs = ["test/netconf_test.c"],
    copts = _COPTS,
    deps = [":netconf"],
)

# Where the sound server plays (the jack or a USB sound device): the kernel's
# list read and soundd's options written, both pure.
cc_library(
    name = "soundout",
    srcs = ["src/soundout.c"],
    hdrs = ["src/soundout.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = ["//userland/ui/apps:__subpackages__"],
)

# The output chosen put into effect (soundd's options written, the server
# started again): System Settings' and the Sound Recorder's.
cc_library(
    name = "soundapply",
    srcs = ["src/soundapply.c"],
    hdrs = ["src/soundapply.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = ["//userland/ui/apps:__subpackages__"],
    deps = [":soundout"],
)

cc_test(
    name = "soundout_test",
    size = "small",
    srcs = ["test/soundout_test.c"],
    copts = _COPTS,
    deps = [":soundout"],
)

# The sound server's volumes and 3D effect, from outside it: words in the
# streams area soundd reads (its streams.h).
cc_library(
    name = "mixer",
    srcs = ["src/mixer.c"],
    hdrs = ["src/mixer.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = ["//userland/ui/apps:__subpackages__"],
    deps = ["//userland/soundd:stream_client"],
)

cc_test(
    name = "mixer_test",
    size = "small",
    srcs = ["test/mixer_test.c"],
    copts = _COPTS,
    deps = [":mixer"],
)

# The time zone as /etc/localtime, made from a short table of zones.
cc_library(
    name = "tzfile",
    srcs = ["src/tzfile.c"],
    hdrs = ["src/tzfile.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "tzfile_test",
    size = "small",
    srcs = ["test/tzfile_test.c"],
    copts = _COPTS,
    deps = [":tzfile"],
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
        "//userland/soundd:usbin",
        "//userland/ui/libui",
        "//userland/ui/protocol:desktop_settings",
        ":facts",
        ":mixer",
        ":netconf",
        ":soundapply",
        ":soundout",
        ":tzfile",
    ],
)
