load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# areactl: the named shared areas' policy into the kernel (plan X1.4).
go_library(
    name = "areactl_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/areactl",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/areafiles",
        "//userland/quokkaos/internal/areas",
    ],
)

go_binary(
    name = "areactl",
    embed = [":areactl_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "areactl_riscv64",
    embed = [":areactl_lib"],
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
