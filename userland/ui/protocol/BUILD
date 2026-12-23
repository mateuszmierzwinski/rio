load("@rules_cc//cc:defs.bzl", "cc_library", "cc_test")

# The window protocol's shared layout (plan E4.6): displayd and libui.
cc_library(
    name = "protocol",
    hdrs = ["window_proto.h"],
    includes = ["."],
    visibility = ["//userland/ui:__subpackages__"],
)

# The desktop's settings file: displayd reads it, Preferences writes it.
cc_library(
    name = "desktop_settings",
    srcs = ["desktop_settings.c"],
    hdrs = ["desktop_settings.h"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    includes = ["."],
    visibility = ["//userland/ui:__subpackages__"],
)

cc_test(
    name = "desktop_settings_test",
    size = "small",
    srcs = ["desktop_settings_test.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    deps = [":desktop_settings"],
)
