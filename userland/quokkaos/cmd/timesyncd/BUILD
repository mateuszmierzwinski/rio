load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# timesyncd: the board's wall clock from a time server (SNTP), a QuokkaOS
# service — the VisionFive 2 has no real-time clock.
go_library(
    name = "timesyncd_lib",
    srcs = [
        "adapters.go",
        "errors.go",
        "interfaces.go",
        "main.go",
        "syncer.go",
    ],
    importpath = "mattmierzwinski.com/rio/userland/quokkaos/cmd/timesyncd",
    visibility = ["//visibility:private"],
    deps = [
        "//userland/quokkaos/internal/adapters/coreos",
        "//userland/quokkaos/internal/sntp",
    ],
)

go_binary(
    name = "timesyncd",
    embed = [":timesyncd_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "timesyncd_riscv64",
    embed = [":timesyncd_lib"],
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
    name = "timesyncd_test",
    size = "small",
    srcs = [
        "adapters_test.go",
        "syncer_test.go",
    ],
    embed = [":timesyncd_lib"],
    deps = ["//userland/quokkaos/internal/sntp"],
)
