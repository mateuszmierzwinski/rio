load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# openrc-run: the interpreter of /etc/init.d scripts (#!/sbin/openrc-run).
go_library(
    name = "openrc-run_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/openrc-run",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/rcstate",
        "//userland/quokkaos/internal/adapters/shellos",
        "//userland/quokkaos/internal/openrc",
        "//userland/quokkaos/internal/ready",
    ],
)

go_binary(
    name = "openrc-run",
    embed = [":openrc-run_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "openrc-run_riscv64",
    embed = [":openrc-run_lib"],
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
