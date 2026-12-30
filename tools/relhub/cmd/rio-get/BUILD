load("@io_bazel_rules_go//go:def.bzl", "go_binary", "go_library", "go_test")

# The composition root of the board's client (Rule 7.3): flags, the
# configuration file, the real disk, the hub over HTTP.
go_library(
    name = "rio-get_lib",
    srcs = [
        "errors.go",
        "main.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/relhub/cmd/rio-get",
    visibility = ["//visibility:private"],
    deps = [
        "//tools/relhub/internal/adapters/hubhttp",
        "//tools/relhub/internal/adapters/installfs",
        "//tools/relhub/internal/adapters/keydir",
        "//tools/relhub/internal/adapters/sysclock",
        "//tools/relhub/internal/client",
        "//tools/relhub/internal/hubconf",
        "//tools/relhub/internal/version",
    ],
)

# rio-get for this workstation: how it is tried before a board is involved.
go_binary(
    name = "rio-get",
    embed = [":rio-get_lib"],
    pure = "on",
    static = "on",
    visibility = ["//visibility:public"],
)

# The board's build: a static linux/riscv64 binary minikern loads unchanged.
go_binary(
    name = "rio-get_riscv64",
    embed = [":rio-get_lib"],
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
    name = "rio-get_test",
    size = "small",
    srcs = ["main_test.go"],
    embed = [":rio-get_lib"],
    deps = ["//tools/relhub/internal/client"],
)
