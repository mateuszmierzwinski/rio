load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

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
    copts = _COPTS,
    includes = ["."],
    visibility = ["//userland/ui:__subpackages__"],
)

cc_test(
    name = "desktop_settings_test",
    size = "small",
    srcs = ["desktop_settings_test.c"],
    copts = _COPTS,
    deps = [":desktop_settings"],
)

# The desktop's clipboard: one text in a named area, put and taken by the
# programs themselves.
cc_library(
    name = "clipboard",
    srcs = ["clipboard.c"],
    hdrs = ["clipboard.h"],
    copts = _COPTS,
    includes = ["."],
    visibility = ["//userland/ui:__subpackages__"],
)

cc_test(
    name = "clipboard_test",
    size = "small",
    srcs = ["clipboard_test.c"],
    copts = _COPTS,
    deps = [":clipboard"],
)

# The clipboard from a shell: `rio-clip get`, `rio-clip put [text]`.
cc_binary(
    name = "rio-clip",
    srcs = ["rio_clip.c"],
    copts = _COPTS,
    deps = [":clipboard"],
)

# A shortcut file (.lnk): the Menu and the desktop show them, Files starts
# and edits them.
cc_library(
    name = "shortcut",
    srcs = ["shortcut.c"],
    hdrs = ["shortcut.h"],
    copts = _COPTS,
    includes = ["."],
    visibility = ["//userland/ui:__subpackages__"],
)

cc_test(
    name = "shortcut_test",
    size = "small",
    srcs = ["shortcut_test.c"],
    copts = _COPTS,
    deps = [":shortcut"],
)
