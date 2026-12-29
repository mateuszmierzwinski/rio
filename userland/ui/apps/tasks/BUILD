load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# One picture of the machine from a copy of /dev/system_info: checked, then
# decoded, with the rates between two pictures. Pure and host-tested.
cc_library(
    name = "sysarea",
    srcs = ["src/sysarea.c"],
    hdrs = ["src/sysarea.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = ["//kernel:sysinfo_layout"],
)

cc_test(
    name = "sysarea_test",
    size = "small",
    srcs = ["test/sysarea_test.c"],
    copts = _COPTS,
    deps = [
        "//kernel:sysinfo_layout",
        ":sysarea",
    ],
)

# What is read as text because the area does not carry it: interfaces,
# sockets, the temperature's extremes, volumes, the processor's name.
cc_library(
    name = "procfacts",
    srcs = ["src/procfacts.c"],
    hdrs = ["src/procfacts.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "procfacts_test",
    size = "small",
    srcs = ["test/procfacts_test.c"],
    copts = _COPTS,
    deps = [":procfacts"],
)

# What the tabs show, as text ready to draw: figures, a chart's past, the
# tables. Pure and host-tested.
cc_library(
    name = "pages",
    srcs = ["src/pages.c"],
    hdrs = ["src/pages.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [
        ":procfacts",
        ":sysarea",
    ],
)

cc_test(
    name = "pages_test",
    size = "small",
    srcs = ["test/pages_test.c"],
    copts = _COPTS,
    deps = [":pages"],
)

# The task manager (plan E4.20): a window of libui with the tabs of
# glasstasks. build_board.sh makes the board's binary.
cc_binary(
    name = "rio-tasks",
    srcs = [
        "src/draw.c",
        "src/draw.h",
        "src/tasks_main.c",
    ],
    copts = _COPTS,
    linkopts = ["-lm"],
    deps = [
        "//kernel:sysinfo_layout",
        "//userland/ui/libui",
        ":pages",
        ":procfacts",
        ":sysarea",
    ],
)
