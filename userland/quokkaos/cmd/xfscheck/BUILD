load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# xfscheck: minikern's live check of a mounted XFS volume (XFSCHECK), writing
# nothing; non-zero exit when anything is found.
go_library(
    name = "xfscheck_lib",
    srcs = [
        "checker.go",
        "interfaces.go",
        "main.go",
        "report.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/xfscheck",
    visibility = ["//visibility:private"],
)

go_binary(
    name = "xfscheck",
    embed = [":xfscheck_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "xfscheck_riscv64",
    embed = [":xfscheck_lib"],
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
    name = "xfscheck_test",
    srcs = ["checker_test.go"],
    embed = [":xfscheck_lib"],
)
