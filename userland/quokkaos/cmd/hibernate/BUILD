load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# hibernate: sync, then memory to /hibernate through /sys/power (plan S1.7).
go_library(
    name = "hibernate_lib",
    srcs = [
        "errors.go",
        "hibernate.go",
        "interfaces.go",
        "main.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/hibernate",
    visibility = ["//visibility:private"],
)

go_binary(
    name = "hibernate",
    embed = [":hibernate_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "hibernate_riscv64",
    embed = [":hibernate_lib"],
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
    name = "hibernate_test",
    srcs = ["hibernate_test.go"],
    embed = [":hibernate_lib"],
)
