load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# mtp: a phone's or a camera's files read over USB (PTP, MTP), through the
# kernel's /dev/usbbulk (plan K10.4).
go_library(
    name = "mtp_lib",
    srcs = [
        "errors.go",
        "interfaces.go",
        "main.go",
        "models.go",
        "store.go",
        "tools.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/mtp",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/usbbulk",
        "//userland/quokkaos/internal/ptp",
    ],
)

go_binary(
    name = "mtp",
    embed = [":mtp_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "mtp_riscv64",
    embed = [":mtp_lib"],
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
    name = "mtp_test",
    size = "small",
    srcs = ["tools_test.go"],
    embed = [":mtp_lib"],
    deps = [
        "//userland/quokkaos/internal/adapters/usbbulk",
        "//userland/quokkaos/internal/ptp",
    ],
)
