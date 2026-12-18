load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# less: the pager (/bin/less; /bin/more links to it and pages as more).
go_library(
    name = "less_lib",
    srcs = [
        "main.go",
        "run.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/less",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/rawterm",
        "//userland/quokkaos/internal/pager",
    ],
)

go_test(
    name = "less_test",
    size = "small",
    srcs = ["run_test.go"],
    embed = [":less_lib"],
)

go_binary(
    name = "less",
    embed = [":less_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "less_riscv64",
    embed = [":less_lib"],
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
