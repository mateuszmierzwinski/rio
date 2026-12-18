load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library")

# nettools: ifconfig, route, netstat, arp, ping (/bin/nettools; each command links to it).
go_library(
    name = "nettools_lib",
    srcs = ["main.go"],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/nettools",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/netos",
        "//userland/quokkaos/internal/nettools",
    ],
)

go_binary(
    name = "nettools",
    embed = [":nettools_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "nettools_riscv64",
    embed = [":nettools_lib"],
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
