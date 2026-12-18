load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

go_library(
    name = "openrc_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/openrc",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/control",
    ],
)

go_binary(
    name = "openrc",
    embed = [":openrc_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_binary(
    name = "openrc_riscv64",
    embed = [":openrc_lib"],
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
