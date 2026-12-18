load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# sh: QuokkaOS's shell (internal/shell), built in commands for a system with no coreutils.
go_library(
    name = "sh_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/sh",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/shellos",
        "//userland/quokkaos/internal/shell",
        "//userland/quokkaos/internal/shell/port",
        "@org_golang_x_sys//unix",
    ],
)

go_binary(
    name = "sh",
    embed = [":sh_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "sh_riscv64",
    embed = [":sh_lib"],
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
