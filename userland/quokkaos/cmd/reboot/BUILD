load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# reboot: sync, then restart or power off (the board has no power relay).
go_library(
    name = "reboot_lib",
    srcs = [
        "farewell.go",
        "interfaces.go",
        "main.go",
        "restart.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/reboot",
    visibility = ["//visibility:private"],
)

go_binary(
    name = "reboot",
    embed = [":reboot_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "reboot_riscv64",
    embed = [":reboot_lib"],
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

go_test(
    name = "reboot_test",
    srcs = [
        "farewell_test.go",
        "restart_test.go",
    ],
    embed = [":reboot_lib"],
)
