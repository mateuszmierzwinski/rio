load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "procsource",
    srcs = [
        "errors.go",
        "interfaces.go",
        "models.go",
        "processes.go",
        "procsource.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/qmc/internal/adapters/procsource",
    visibility = ["//tools/qmc:__subpackages__"],
    deps = [
        "//tools/qmc/internal/metrics",
        "//tools/qmc/internal/proto",
    ],
)

go_test(
    name = "procsource_test",
    size = "small",
    srcs = [
        "processes_test.go",
        "procsource_test.go",
        "utils_test.go",
    ],
    embed = [":procsource"],
    deps = [
        "//tools/qmc/internal/metrics",
        "//tools/qmc/internal/proto",
    ],
)
