load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# The composition root of the console (Rule 7.3): flags, the real
# terminal, signals, and the HTTP client.
go_library(
    name = "qmc_lib",
    srcs = [
        "errors.go",
        "main.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/qmc/cmd/qmc",
    visibility = ["//visibility:private"],
    deps = [
        "//lib/go/termkit/tty",
        "//tools/qmc/internal/adapters/boardapi",
        "//tools/qmc/internal/console",
        "//tools/qmc/internal/version",
    ],
)

# The console, for the workstation. Pure and static: the terminal is
# driven with syscalls, exactly as Lazurite's binary is.
go_binary(
    name = "qmc",
    embed = [":qmc_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

go_test(
    name = "qmc_test",
    size = "small",
    srcs = ["main_test.go"],
    embed = [":qmc_lib"],
)
