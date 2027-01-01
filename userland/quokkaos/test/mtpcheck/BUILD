load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# mtpcheck: the path to a device that gives files, checking itself; /init
# under QEMU beside the emulator's MTP device (kernel/test/mtp_qemu_test.sh,
# plan K10.4).
go_library(
    name = "mtpcheck_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/test/mtpcheck",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/usbbulk",
        "//userland/quokkaos/internal/ptp",
    ],
)

go_binary(
    name = "mtpcheck_riscv64",
    embed = [":mtpcheck_lib"],
    gc_linkopts = [
        "-s",
        "-w",
    ],
    goarch = "riscv64",
    goos = "linux",
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)
