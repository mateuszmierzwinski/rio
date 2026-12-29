load("@rules_cc//cc:defs.bzl", "cc_binary")

# K10.7: partitioning and formatting from a program's side, run as /init in
# QEMU with an empty USB stick (kernel/test/disktool_qemu_test.sh, which then
# has sfdisk, xfs_repair and fsck.fat judge the stick). musl-only.
cc_binary(
    name = "disktool_test",
    srcs = ["disktool_test.c"],
    copts = ["-Wall", "-Wextra", "-Werror", "-Wno-unused-result"],
    target_compatible_with = ["//platforms:musl"],
    linkopts = ["-static"],
    deps = ["//tests/userland/check"],
)
