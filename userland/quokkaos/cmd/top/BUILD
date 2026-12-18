load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# top: processes, CPU and memory, refreshed — over minikern's /proc.
go_library(
    name = "top_lib",
    srcs = [
        "interfaces.go",
        "main.go",
        "models.go",
        "monitor.go",
        "output.go",
        "terminal.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/top",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/procfs",
        "//userland/quokkaos/internal/stats",
        "@org_golang_x_sys//unix",
    ],
)

go_binary(
    name = "top",
    embed = [":top_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "top_riscv64",
    embed = [":top_lib"],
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
    name = "top_test",
    size = "small",
    srcs = [
        "monitor_test.go",
        "utils_test.go",
    ],
    embed = [":top_lib"],
    deps = ["//userland/quokkaos/internal/stats"],
)
