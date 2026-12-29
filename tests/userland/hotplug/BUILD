load("@rules_cc//cc:defs.bzl", "cc_binary")

# K10.1: a USB stick pulled out and another plugged in, from a program's
# side, run as /init in QEMU while kernel/test/hotplug_qemu_test.sh pulls
# and plugs through the emulator's monitor. musl-only.
cc_binary(
    name = "hotplug_test",
    srcs = ["hotplug_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
