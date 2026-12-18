load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

go_library(
    name = "rc-service_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/rc-service",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/osfs",
        "//userland/quokkaos/internal/rctools",
    ],
)

go_binary(
    name = "rc-service",
    embed = [":rc-service_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_binary(
    name = "rc-service_riscv64",
    embed = [":rc-service_lib"],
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
