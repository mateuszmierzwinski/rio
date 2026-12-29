load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# The disks as the kernel lists them, and a partition layout being edited.
# Pure and host-tested.
cc_library(
    name = "disklist",
    srcs = ["src/disklist.c"],
    hdrs = ["src/disklist.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "disklist_test",
    size = "small",
    srcs = ["test/disklist_test.c"],
    copts = _COPTS,
    deps = [":disklist"],
)

# Erasing and partitioning as steps in order. Pure and host-tested.
cc_library(
    name = "plan",
    srcs = ["src/plan.c"],
    hdrs = ["src/plan.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
    deps = [":disklist"],
)

cc_test(
    name = "plan_test",
    size = "small",
    srcs = ["test/plan_test.c"],
    copts = _COPTS,
    deps = [
        ":disklist",
        ":plan",
    ],
)

# The defragmenter's picture of a volume (plan K10.11): the grid, the kernel's
# texts, the marks of a move. Pure and host-tested.
cc_library(
    name = "defrag",
    srcs = ["src/defrag.c"],
    hdrs = ["src/defrag.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "defrag_test",
    size = "small",
    srcs = ["test/defrag_test.c"],
    copts = _COPTS,
    deps = [":defrag"],
)

# The disk tool (plan K10.7): a window of libui in the manner of a Mac's
# Disk Utility, and with -format the formatter alone. build_board.sh makes
# the board's binary.
cc_binary(
    name = "rio-disks",
    srcs = [
        "src/defrag_run.c",
        "src/defrag_run.h",
        "src/disks_main.c",
        "src/widgets.c",
        "src/widgets.h",
    ],
    copts = _COPTS,
    linkopts = [
        "-lm",
        "-lpthread",
    ],
    deps = [
        "//userland/ui/libui",
        ":defrag",
        ":disklist",
        ":plan",
    ],
)
