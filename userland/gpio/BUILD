load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")

# riogpio: RIO's GPIO library (plan K11.7), the 40-pin header's pads for
# programs, over the kernel's /dev/gpio; and `gpio`, the same from a shell.
# The board's build uses the B1 musl toolchain (build_board.sh).

package(default_visibility = ["//visibility:public"])

_COPTS = [
    "-std=gnu11",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
]

cc_library(
    name = "riogpio",
    srcs = ["src/riogpio.c"],
    hdrs = ["src/riogpio.h"],
    copts = _COPTS,
    strip_include_prefix = "src",
)

cc_binary(
    name = "gpio",
    srcs = ["src/gpio_main.c"],
    copts = _COPTS,
    deps = [":riogpio"],
)

# The library's layout of the kernel's answers against the kernel's own.
cc_test(
    name = "abi_test",
    size = "small",
    srcs = [
        "//kernel:gpio_abi_headers",
        "test/abi_test.c",
    ],
    copts = _COPTS + ["-Ikernel/src"],
    deps = [":riogpio"],
)
