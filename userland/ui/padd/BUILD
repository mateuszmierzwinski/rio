load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

_COPTS = [
    "-std=gnu11",
    "-Wall",
    "-Wextra",
    "-Werror",
]

# Which USB device is which pad: the service's table. Pure and host-tested.
cc_library(
    name = "padset",
    srcs = ["src/padset.c"],
    hdrs = ["src/padset.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_test(
    name = "padset_test",
    size = "small",
    srcs = ["test/padset_test.c"],
    copts = _COPTS,
    deps = [":padset"],
)

# K10.13: the pad service. Built for the board by build_board.sh; this
# target keeps it compiling.
cc_binary(
    name = "rio-padd",
    srcs = ["src/padd_main.c"],
    copts = _COPTS,
    deps = [
        "//userland/ui/protocol:pads",
        ":padset",
    ],
)
