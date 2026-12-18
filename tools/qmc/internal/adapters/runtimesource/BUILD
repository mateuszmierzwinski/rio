load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "runtimesource",
    srcs = [
        "interfaces.go",
        "runtimesource.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/qmc/internal/adapters/runtimesource",
    visibility = ["//tools/qmc:__subpackages__"],
    deps = [
        "//tools/qmc/internal/metrics",
        "//tools/qmc/internal/proto",
    ],
)

go_test(
    name = "runtimesource_test",
    size = "small",
    srcs = ["runtimesource_test.go"],
    embed = [":runtimesource"],
    deps = ["//tools/qmc/internal/proto"],
)
