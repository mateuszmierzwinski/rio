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
    visibility = ["//userland/ui:__subpackages__"],
    deps = ["//userland/soundd:stream_client"],
)

cc_test(
    name = "mixer_test",
    size = "small",
    srcs = ["test/mixer_test.c"],
    copts = _COPTS,
    deps = [":mixer"],
)

# The 3D effect and its parameters, from outside the sound server: words in
# the streams area checked against the table soundd and Settings share.
cc_library(
    name = "soundeffect",
    srcs = ["src/soundeffect.c"],
    hdrs = ["src/soundeffect.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        "//userland/soundd:effect_params",
        "//userland/soundd:stream_client",
    ],
)

cc_test(
    name = "soundeffect_test",
    size = "small",
    srcs = ["test/soundeffect_test.c"],
    copts = _COPTS,
    deps = [":soundeffect"],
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

# The Hardware view's list, made of the kernel's files. Pure and host-tested.
cc_library(
    name = "hardware",
    srcs = ["src/hardware.c"],
    hdrs = ["src/hardware.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "hardware_test",
    size = "small",
    srcs = ["test/hardware_test.c"],
    copts = _COPTS,
    deps = [":hardware"],
)

# The Internet Sharing and Firewall views' files, and the kernel's word on
# both. Pure and host-tested (rio-network hands the files' words on).
cc_library(
    name = "policyconf",
    srcs = ["src/policyconf.c"],
    hdrs = ["src/policyconf.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "policyconf_test",
    size = "small",
    srcs = ["test/policyconf_test.c"],
    copts = _COPTS,
    deps = [":policyconf"],
)

# The Printers view's file: the print service's printers. Pure and
# host-tested (an address is typed by a person and handed to lpadmin).
cc_library(
    name = "printersconf",
    srcs = ["src/printersconf.c"],
    hdrs = ["src/printersconf.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "printersconf_test",
    size = "small",
    srcs = ["test/printersconf_test.c"],
    copts = _COPTS,
    deps = [":printersconf"],
)

# The Wi-Fi view's two files: the service's status and the settings it
# follows. Pure and host-tested (the status names what is on the air).
cc_library(
    name = "wifistat",
    srcs = ["src/wifistat.c"],
    hdrs = ["src/wifistat.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    visibility = ["//userland/ui:__subpackages__"],
)

cc_test(
    name = "wifistat_test",
    size = "small",
    srcs = ["test/wifistat_test.c"],
    copts = _COPTS,
    deps = [":wifistat"],
)

# The Xbox controller's layout as a picture's parts. Pure and host-tested.
cc_library(
    name = "padview",
    srcs = ["src/padview.c"],
    hdrs = ["src/padview.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//userland/ui/protocol:pads"],
)

cc_test(
    name = "padview_test",
    size = "small",
    srcs = ["test/padview_test.c"],
    copts = _COPTS,
    deps = [":padview"],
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
        "//userland/gpio:riogpio",
        "//userland/soundd:usbin",
        "//userland/ui/apps/paint:png",
        "//userland/ui/libui",
        "//userland/ui/protocol:btstatus",
        "//userland/ui/protocol:desktop_settings",
        "//userland/ui/protocol:pads",
        ":facts",
        ":hardware",
        ":mixer",
        ":netconf",
        ":padview",
        ":policyconf",
        ":printersconf",
        ":soundapply",
        ":soundeffect",
        ":soundout",
        ":tzfile",
        ":wifistat",
    ],
)
