load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# libui — a program's side of RIO's windows (plan E4.6; X2.1, our own toolkit).
cc_library(
    name = "libui",
    srcs = [
        "src/ui.c",
        "src/ui_menu.c",
        "src/ui_popup.c",
    ],
    hdrs = [
        "src/ui.h",
        "src/ui_menu.h",
        "src/ui_popup.h",
    ],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    strip_include_prefix = "src",
    visibility = ["//visibility:public"],
    deps = [
        "//userland/ui/canvas",
        "//userland/ui/protocol",
    ],
)

cc_binary(
    name = "uidemo",
    srcs = ["src/uidemo_main.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    deps = [":libui"],
)

# The menu's geometry and what a pointer does to it, with no font and no
# server.
cc_test(
    name = "ui_menu_test",
    size = "small",
    srcs = ["test/ui_menu_test.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    deps = [":libui"],
)

# The right-click menu's geometry and what a pointer does to it.
cc_test(
    name = "ui_popup_test",
    size = "small",
    srcs = ["test/ui_popup_test.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    deps = [":libui"],
)

# What a program drew is put where the desktop reads it only where it said so.
cc_test(
    name = "ui_shown_test",
    size = "small",
    srcs = ["test/ui_shown_test.c"],
    copts = [
        "-std=gnu11",
        "-Wall",
        "-Wextra",
        "-Werror",
    ],
    deps = [":libui"],
)
