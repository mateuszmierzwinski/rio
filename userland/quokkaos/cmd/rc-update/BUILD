load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

go_library(
    name = "rc-update_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/rc-update",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/osfs",
        "//userland/quokkaos/internal/adapters/rclinks",
        "//userland/quokkaos/internal/rctools",
    ],
)

go_binary(
    name = "rc-update",
    embed = [":rc-update_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_binary(
    name = "rc-update_riscv64",
    embed = [":rc-update_lib"],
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
