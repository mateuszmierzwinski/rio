load("@rules_cc//cc:defs.bzl", "cc_binary")

# E4.5: /dev/hid from a program's side, run as /init in QEMU with a USB
# keyboard and mouse while kernel/test/hid_qemu_test.sh types and moves
# through the emulator's monitor. musl-only.
cc_binary(
    name = "hid_test",
    srcs = ["hid_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
