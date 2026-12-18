load("@io_bazel_rules_go//go:def.bzl", "go_library", "go_test")

go_library(
    name = "regress",
    srcs = [
        "baseline.go",
        "checks.go",
        "errors.go",
        "interfaces.go",
        "models.go",
        "nanog_check.go",
        "output.go",
        "suite.go",
        "utils.go",
    ],
    importpath = "mattmierzwinski.com/rio/tools/goregress/internal/core/regress",
    visibility = ["//tools/goregress:__subpackages__"],
)

# utils_test.go is white-box (package regress); suite_test.go is external
# (package regress_test) so it can use ./mocks without an import cycle.
go_test(
    name = "regress_test",
    size = "small",
    srcs = [
        "baseline_test.go",
        "suite_test.go",
        "utils_test.go",
    ],
    embed = [":regress"],
    deps = [
        "//tools/goregress/internal/core/regress/mocks",
        "@org_uber_go_mock//gomock",
    ],
)
