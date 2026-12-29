load("@rules_cc//cc:defs.bzl", "cc_binary")

# K10.1: a keyboard plugged in, pulled out with a key held, and another
# plugged in, while the system runs; run as /init in QEMU with no keyboard
# at boot (kernel/test/hidplug_qemu_test.sh plugs and types). musl-only.
cc_binary(
    name = "hidplug_test",
    srcs = ["hidplug_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
