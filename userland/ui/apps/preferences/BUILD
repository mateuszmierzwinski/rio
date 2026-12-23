load("@rules_cc//cc:defs.bzl", "cc_binary")

# Preferences (Matt 2026-12-23: real programs on the desktop): a window of
# libui on the desktop's settings file, whose reading and writing is
# //userland/ui/protocol:desktop_settings (tested there).
cc_binary(
    name = "rio-preferences",
    srcs = ["src/prefs_main.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    linkopts = ["-lm"],
    deps = [
        "//userland/ui/libui",
        "//userland/ui/protocol:desktop_settings",
    ],
)
