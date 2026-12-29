load("@rules_cc//cc:defs.bzl", "cc_binary")

# K10.1: two USB disks at once, one of them behind a hub, each with its own
# name; run as /init in QEMU while kernel/test/twodisks_qemu_test.sh pulls and
# plugs. musl-only.
cc_binary(
    name = "twodisks_test",
    srcs = ["twodisks_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
