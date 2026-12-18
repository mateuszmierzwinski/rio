# RIO's target platforms.
#
# riscv64_linux_musl: RIO's musl userland on the VisionFive 2 (the U74's
# rv64gc, lp64d), built by the riscv64-linux-musl GCC toolchain
# (tools/toolchain/musl_repo.bzl). Select it with
#   bazel build --platforms=//platforms:riscv64_linux_musl <targets>
# The constraint "musl" keeps the toolchain from matching any other riscv64
# Linux platform (a glibc one, for the Linux oracle, would get its own).
package(default_visibility = ["//visibility:public"])

constraint_setting(name = "libc")

constraint_value(
    name = "musl",
    constraint_setting = ":libc",
)

platform(
    name = "riscv64_linux_musl",
    constraint_values = [
        "@platforms//os:linux",
        "@platforms//cpu:riscv64",
        ":musl",
    ],
)
