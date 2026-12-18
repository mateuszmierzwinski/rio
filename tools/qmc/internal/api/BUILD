load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "api",
    srcs = [
        "controller.go",
        "interfaces.go",
        "models.go",
        "output.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/qmc/internal/api",
    visibility = ["//tools/qmc:__subpackages__"],
    deps = [
        "//tools/qmc/internal/metrics",
        "//tools/qmc/internal/proto",
    ],
)

go_test(
    name = "api_test",
    size = "small",
    srcs = [
        "controller_test.go",
        "utils_test.go",
    ],
    embed = [":api"],
    deps = [
        "//tools/qmc/internal/metrics",
        "//tools/qmc/internal/proto",
    ],
)
